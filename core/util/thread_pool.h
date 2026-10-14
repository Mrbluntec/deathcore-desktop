#pragma once
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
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
class ThreadPool {
public:
    ThreadPool() = default;
    ~ThreadPool() { stop(); }
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    void start(size_t numThreads) {
        stop(); // idempotente: si ya estaba corriendo, reinicia limpio
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stopping_ = false;
        }
        workers_.reserve(numThreads);
        for (size_t i = 0; i < numThreads; ++i) {
            workers_.emplace_back([this] { workerLoop(); });
        }
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (workers_.empty()) return;
            stopping_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_) if (t.joinable()) t.join();
        workers_.clear();
        // Drena cualquier tarea residual sin ejecutarla (no debería quedar ninguna
        // en uso normal, ya que render() siempre espera sus futures antes del próximo frame).
        std::lock_guard<std::mutex> lk(mtx_);
        while (!tasks_.empty()) tasks_.pop();
    }

    template <class F>
    auto submit(F&& f) -> std::future<std::invoke_result_t<F>> {
        using R = std::invoke_result_t<F>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));
        std::future<R> fut = task->get_future();
        {
            std::lock_guard<std::mutex> lk(mtx_);
            tasks_.emplace([task] { (*task)(); });
        }
        cv_.notify_one();
        return fut;
    }

private:
    void workerLoop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_.wait(lk, [this] { return stopping_ || !tasks_.empty(); });
                if (stopping_ && tasks_.empty()) return;
                job = std::move(tasks_.front());
                tasks_.pop();
            }
            job();
        }
    }

    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    std::mutex mtx_;
    std::condition_variable cv_;
    bool stopping_ = false;
};

} // namespace dcore
