// Deathcore Studio · Pruebas del ThreadPool.
//
// Auditoría 2026-10-20: el pool tenía tres formas de colgarse y ninguna
// estaba probada:
//   1. submit() después de stop() encolaba la tarea sin workers vivos: el
//      future nunca se completaba y quien esperaba se quedaba colgado para
//      siempre.
//   2. start(0) creaba un pool sin workers: idéntico cuelgue.
//   3. stop() esperaba join() sin límite: una tarea atascada bloqueaba el
//      cierre de la aplicación.
#include "core/util/thread_pool.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}
} // namespace

int main() {
    std::cout << "dcore_thread_pool_tests: pool de hilos\n";
    using namespace std::chrono_literals;

    // ── start(0) debe rechazar ───────────────────────────────────────
    {
        dcore::ThreadPool pool;
        bool threw = false;
        try {
            pool.start(0);
        } catch (const std::invalid_argument&) {
            threw = true;
        } catch (...) {
        }
        check(threw, "start(0) lanza invalid_argument");
    }

    // ── submit() después de stop() debe rechazar, no colgar ─────────
    {
        dcore::ThreadPool pool;
        pool.start(2);
        pool.stop();
        bool threw = false;
        try {
            auto f = pool.submit([] { return 1; });
            (void)f;
        } catch (const std::runtime_error&) {
            threw = true;
        } catch (...) {
        }
        check(threw, "submit() tras stop() lanza runtime_error (antes colgaba para siempre)");
    }

    // ── las tareas se ejecutan y los futures se completan ───────────
    {
        dcore::ThreadPool pool;
        pool.start(4);
        std::atomic<int> counter{0};
        std::vector<std::future<void>> futures;
        for (int i = 0; i < 200; ++i)
            futures.push_back(pool.submit([&counter] { counter.fetch_add(1); }));
        for (auto& f : futures) f.get();
        check(counter.load() == 200, "las 200 tareas se ejecutan y sus futures se completan");
        pool.stop();
    }

    // ── una excepción dentro de la tarea no mata al worker ──────────
    {
        dcore::ThreadPool pool;
        pool.start(2);
        auto bad = pool.submit([]() -> int { throw std::runtime_error("boom"); });
        bool caught = false;
        try {
            bad.get();
        } catch (const std::runtime_error&) {
            caught = true;
        }
        check(caught, "la excepción de una tarea llega al future");
        // El pool sigue vivo: la siguiente tarea se ejecuta.
        auto good = pool.submit([] { return 42; });
        check(good.get() == 42, "el pool sigue funcionando tras una excepción");
        pool.stop();
    }

    // ── stop() es idempotente ───────────────────────────────────────
    {
        dcore::ThreadPool pool;
        pool.start(2);
        pool.stop();
        pool.stop();
        pool.stop();
        check(true, "stop() repetido no rompe nada");
    }

    // ── stop() no se cuelga con una tarea atascada ───────────────────
    {
        dcore::ThreadPool pool;
        pool.start(1);
        std::atomic<bool> release{false};
        auto stuck = pool.submit([&release] {
            while (!release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        });
        const auto t0 = std::chrono::steady_clock::now();
        pool.stop();   // debe volver en un plazo acotado
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        release.store(true);
        stuck.wait();
        check(ms < 10'000, "stop() vuelve con una tarea atascada (tardó " + std::to_string(ms) + " ms)");
    }

    // ── arranque con un número de hilos válido ───────────────────────
    {
        dcore::ThreadPool pool;
        pool.start(3);
        std::atomic<int> n{0};
        std::vector<std::future<void>> fs;
        for (int i = 0; i < 50; ++i) fs.push_back(pool.submit([&n] { n.fetch_add(1); }));
        for (auto& f : fs) f.get();
        check(n.load() == 50, "start(3) ejecuta todas las tareas");
    }

    if (g_fail) {
        std::cerr << "dcore_thread_pool_tests: " << g_fail << " fallos de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "dcore_thread_pool_tests: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
