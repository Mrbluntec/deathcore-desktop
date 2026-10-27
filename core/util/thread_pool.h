#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

namespace dcore {

// Auditoria 2026-09-08: FrameRenderer::render() lanzaba std::async(std::launch::async,...)
// una vez por capa activa y por frame (hasta 5x/frame en PiP/multicam/transiciones),
// lo que implica crear y destruir hilos del OS en el hot path de render — exactamente
// lo que la arquitectura del motor prohibe en otros lados (decode workers, audio mixer,
// etc. son todos hilos persistentes). ThreadPool reemplaza eso por N workers persistentes
// creados una sola vez en FrameRenderer::init() y unidos en destroy(): el trabajo por
// frame pasa a ser solo encolar una lambda + esperar el future, sin syscalls de
// creación/destrucción de hilo.
//
// Auditoria 2026-10-20 (corrección de bloqueos):
//   - submit() después de stop() encolaba la tarea sin ningún worker vivo: el
//     future nunca se completaba y quien esperaba se quedaba colgado para siempre.
//   - start(0) creaba un pool sin workers: idéntico cuelgue.
//   - stop() esperaba join() sin límite: una tarea atascada (una lectura de GPU
//     que nunca cierra su fence) bloqueaba el cierre de la aplicación.
//
// El estado compartido (State) vive en un shared_ptr y los workers lo capturan
// por valor: si stop() agota el plazo y suelta un worker atascado, ese worker
// sigue teniendo vivo su propio Estado y no toca el objeto ThreadPool, que ya
// puede destruirse sin use-after-free.
class ThreadPool {
public:
    explicit ThreadPool(size_t numThreads = 0) {
        if (numThreads > 0) start(numThreads);
    }
    ~ThreadPool() { stop(); }
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // numThreads debe ser >= 1: un pool sin workers no puede ejecutar nada.
    void start(size_t numThreads) {
        if (numThreads == 0)
            throw std::invalid_argument("ThreadPool::start: se necesita al menos un hilo");
        stop(); // idempotente: si ya estaba corriendo, reinicia limpio
        auto st = std::make_shared<State>();
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st_ = st;
        }
        workers_.reserve(numThreads);
        {
            // El contador se pone ANTES de crear los hilos: si stop() se
            // llama enseguida, un worker que todavía no ha arrancado
            //parecería que no existe y stop() haría join() de un hilo
            // atascado (bloqueo infinito).
            std::lock_guard<std::mutex> lk(st->mtx);
            st->active = numThreads;
        }
        for (size_t i = 0; i < numThreads; ++i) {
            workers_.emplace_back([st] { workerLoop(st); });
        }
    }

    // Detiene el pool. Espera hasta kStopTimeout a que terminen los workers; los
    // que no terminen se sueltan (detach) y siguen vivos con su propio Estado,
    // de modo que el cierre de la aplicación no se queda colgado.
    void stop() {
        std::shared_ptr<State> st;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st = st_;
            st_.reset();
        }
        if (!st) {
            // Puede haber workers sueltos de un stop() anterior; uniónalos si
            // ya terminaron.
            for (auto& t : workers_) if (t.joinable()) t.join();
            workers_.clear();
            return;
        }
        {
            std::lock_guard<std::mutex> lk(st->mtx);
            st->stopping = true;
        }
        st->cv.notify_all();
        // Espera acotada a que todos los workers salgan.
        {
            std::unique_lock<std::mutex> lk(st->mtx);
            st->doneCv.wait_for(lk, kStopTimeout, [&st] { return st->active == 0; });
        }
        for (auto& t : workers_) {
            if (!t.joinable()) continue;
            if (finished(st)) t.join();
            else t.detach(); // worker atascado: se lleva su Estado consigo
        }
        workers_.clear();
        // Drena cualquier tarea residual sin ejecutarla (no debería quedar ninguna
        // en uso normal, ya que render() siempre espera sus futures antes del
        // próximo frame).
        std::lock_guard<std::mutex> lk(st->mtx);
        while (!st->tasks.empty()) st->tasks.pop();
    }

    // Lanza std::runtime_error si el pool está detenido: antes la tarea quedaba
    // encolada para siempre y su future nunca se completaba.
    template <class F>
    auto submit(F&& f) -> std::future<std::invoke_result_t<F>> {
        using R = std::invoke_result_t<F>;
        std::shared_ptr<State> st;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st = st_;
        }
        if (!st)
            throw std::runtime_error("ThreadPool::submit: el pool está detenido");
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));
        std::future<R> fut = task->get_future();
        {
            std::lock_guard<std::mutex> lk(st->mtx);
            if (st->stopping)
                throw std::runtime_error("ThreadPool::submit: el pool está detenido");
            st->tasks.emplace([task] { (*task)(); });
        }
        st->cv.notify_one();
        return fut;
    }

    // Ejecuta fn(0) … fn(n-1) repartido entre el pool y el hilo que llama, y
    // vuelve cuando terminaron todas. Para el bucle de dibujo: a diferencia de
    // submit(), no reserva memoria por tarea (sin packaged_task ni future):
    // cada ayudante encolado captura un solo puntero, que cabe en el búfer
    // interno de std::function. Si alguna llamada lanza, se relanza aquí la
    // primera excepción (como future::get()).
    //
    // No se puede llamar desde dentro de una tarea de este mismo pool (el
    // llamador espera a sus ayudantes, que necesitan hilos libres del pool).
    template <class Fn>
    void parallelFor(size_t n, Fn&& fn) {
        if (n == 0) return;
        std::shared_ptr<State> st;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st = st_;
        }
        if (n == 1 || !st) {                       // sin pool o una sola tarea: en el sitio
            for (size_t i = 0; i < n; ++i) fn(i);
            return;
        }
        struct Batch {
            std::remove_reference_t<Fn>* fn;
            size_t n;
            std::atomic<size_t> next{0};
            std::mutex m;
            std::condition_variable cv;
            size_t helpersLeft = 0;                // ayudantes que aún pueden tocar el Batch
            std::exception_ptr error;
            void work() {
                for (size_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < n;) {
                    try { (*fn)(i); }
                    catch (...) {
                        std::lock_guard<std::mutex> lk(m);
                        if (!error) error = std::current_exception();
                    }
                }
            }
        } batch;
        batch.fn = &fn;
        batch.n = n;
        size_t helpers = 0;
        {
            std::lock_guard<std::mutex> lk(st->mtx);
            if (!st->stopping) {
                helpers = std::min(n - 1, workers_.size());
                batch.helpersLeft = helpers;
                for (size_t h = 0; h < helpers; ++h)
                    st->tasks.emplace([b = &batch] {
                        b->work();
                        std::lock_guard<std::mutex> lk(b->m);
                        if (--b->helpersLeft == 0) b->cv.notify_one();
                    });
            }
        }
        if (helpers) st->cv.notify_all();
        batch.work();                              // el llamador también trabaja
        // El Batch vive en esta pila: no se vuelve hasta que ningún ayudante
        // pueda tocarlo (incluidos los que se encolaron y aún no empezaron).
        std::unique_lock<std::mutex> lk(batch.m);
        batch.cv.wait(lk, [&batch] { return batch.helpersLeft == 0; });
        if (batch.error) std::rethrow_exception(batch.error);
    }

private:
    struct State {
        std::mutex mtx;
        std::condition_variable cv;
        std::condition_variable doneCv;
        std::queue<std::function<void()>> tasks;
        bool stopping = false;
        size_t active = 0; // workers todavía en su bucle
    };

    static bool finished(const std::shared_ptr<State>& st) {
        std::lock_guard<std::mutex> lk(st->mtx);
        return st->active == 0;
    }

    static void workerLoop(const std::shared_ptr<State>& st) {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lk(st->mtx);
                st->cv.wait(lk, [&st] { return st->stopping || !st->tasks.empty(); });
                if (st->stopping && st->tasks.empty()) break;
                job = std::move(st->tasks.front());
                st->tasks.pop();
            }
            job();
        }
        {
            std::lock_guard<std::mutex> lk(st->mtx);
            --st->active;
        }
        st->doneCv.notify_all();
    }

    static constexpr std::chrono::seconds kStopTimeout{2};

    std::vector<std::thread> workers_;
    std::shared_ptr<State> st_;
    std::mutex mtx_;
};

} // namespace dcore
