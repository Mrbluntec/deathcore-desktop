// Deathcore Studio · La rotoscopia: la máscara que persigue al rasgo.
//
// Es la parte de DATOS de la rotoscopia (núcleo puro: sin GPU, sin plataforma ✓).
// Lo que se comprueba:
//   · el valor por defecto (una máscara corriente NO sigue al rasgo ✓);
//   · el desplazamiento efectivo de la máscara: el suyo más, si sigue al
//     rasgo, el desplazamiento MEDIDO del seguimiento ✓;
//   · la interpolación entre muestras (lineal ✓) y qué pasa fuera del
//     rango medido (la máscara vuelve a su sitio ✓);
//   · los interruptores: «seguir el rasgo» y «quitar el seguimiento» limpian
//     las claves clavadas ✓ (si no, la máscara se quedaría desplazada ✗ y el
//     desplazamiento se sumaría dos veces ✗).
#include "core/timeline/clip.h"
#include "core/timeline/timeline.h"
#include "core/resilience/project_io.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

using namespace dcore;

namespace {
int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

void near(double got, double want, double tol, const char* what) {
    ++g_checks;
    if (std::fabs(got - want) <= tol) return;
    ++g_fail;
    std::printf("[FALLO] %s (obtenido %.6f, esperado %.6f +- %.6f)\n", what, got, want, tol);
}

// Una máscara con el camino en el lienzo (no importa para el desplazamiento,
// pero una máscara de verdad lo lleva ✓).
Mask makeMask() {
    Mask m;
    m.path.vertices.push_back({100.f, 100.f, 0.f, 0.f, 0.f, 0.f, true});
    return m;
}
} // namespace

int main() {
    // ── El valor por defecto ────────────────────────────────────────────────
    {
        Mask m = makeMask();
        check(!m.followsTrack, "una máscara nueva NO sigue al rasgo");
        check(m.track.empty(), "una máscara nueva no trae muestras");
        float x = 99.f, y = 99.f;
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 0.0, 1e-6, "sin claves ni seguimiento, la máscara no se mueve en X");
        near(y, 0.0, 1e-6, "sin claves ni seguimiento, la máscara no se mueve en Y");
    }

    // ── Una máscara que NO sigue: solo manda su desplazamiento propio ──────
    {
        Mask m = makeMask();
        m.px.setKey(0, 10.f);
        m.px.setKey(1'000'000, 20.f);
        m.py.setKey(0, -5.f);
        // Aunque tenga muestras, si el interruptor está apagado no se mueven ✓.
        m.track.push_back({0, 100.f, 100.f});
        m.track.push_back({1'000'000, 200.f, 200.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 500'000, x, y);
        near(x, 15.0, 1e-4, "sin el interruptor, solo cuenta el desplazamiento propio");
        near(y, -5.0, 1e-4, "sin el interruptor, solo cuenta el desplazamiento propio");
    }

    // ── Una máscara que SÍ sigue: el desplazamiento medido se suma ─────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.track.push_back({0, 0.f, 0.f});
        m.track.push_back({1'000'000, 100.f, -40.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 0, x, y);
        near(x, 0.0, 1e-4, "al principio, la máscara está donde se dibujó");
        near(y, 0.0, 1e-4, "al principio, la máscara está donde se dibujó");
        maskOffsetAt(m, 500'000, x, y);
        near(x, 50.0, 1e-3, "a mitad de camino, la mitad del desplazamiento medido");
        near(y, -20.0, 1e-3, "a mitad de camino, la mitad del desplazamiento medido");
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 100.0, 1e-3, "al final, todo el desplazamiento medido");
        near(y, -40.0, 1e-3, "al final, todo el desplazamiento medido");
    }

    // ── El desplazamiento propio se SUMA al medido ──────────────────────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.px.setKey(0, 7.f);
        m.track.push_back({0, 0.f, 0.f});
        m.track.push_back({1'000'000, 20.f, 0.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 27.0, 1e-3, "el desplazamiento propio y el medido se suman");
    }

    // ── Fuera del rango medido: la máscara vuelve a su sitio ───────────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.track.push_back({1'000'000, 30.f, 12.f});
        m.track.push_back({2'000'000, 60.f, 24.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 0, x, y);
        near(x, 0.0, 1e-6, "antes de la primera muestra, la máscara no se mueve");
        near(y, 0.0, 1e-6, "antes de la primera muestra, la máscara no se mueve");
        maskOffsetAt(m, 3'000'000, x, y);
        near(x, 0.0, 1e-6, "después de la última muestra, la máscara no se mueve");
        near(y, 0.0, 1e-6, "después de la última muestra, la máscara no se mueve");
        // Justo en el borde, el valor medido manda ✓.
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 30.0, 1e-4, "en la primera muestra, el valor medido");
        maskOffsetAt(m, 2'000'000, x, y);
        near(x, 60.0, 1e-4, "en la última muestra, el valor medido");
    }

    // ── Una sola muestra: solo cuenta en su instante ───────────────────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.track.push_back({1'000'000, 15.f, 5.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 15.0, 1e-4, "con una sola muestra, en su instante manda");
        near(y, 5.0, 1e-4, "con una sola muestra, en su instante manda");
        maskOffsetAt(m, 1'000'001, x, y);
        near(x, 0.0, 1e-6, "con una sola muestra, fuera de su instante no hay desplazamiento");
    }

    // ── La interpolación es lineal ──────────────────────────────────────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.track.push_back({0, 0.f, 0.f});
        m.track.push_back({1'000'000, 100.f, 0.f});
        m.track.push_back({2'000'000, 100.f, 100.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 250'000, x, y);
        near(x, 25.0, 1e-3, "un cuarto del primer tramo");
        near(y, 0.0, 1e-4, "el segundo tramo todavía no ha empezado");
        maskOffsetAt(m, 1'500'000, x, y);
        near(x, 100.0, 1e-3, "la X se queda");
        near(y, 50.0, 1e-3, "la Y va por la mitad del segundo tramo");
    }

    // ── «Seguir el rasgo»: el interruptor y la limpieza de las claves ───────
    {
        Mask m = makeMask();
        m.px.setKey(0, 12.f);
        m.py.setKey(0, -3.f);
        setMaskFollow(m, true);
        check(m.followsTrack, "«seguir el rasgo» enciende el interruptor");
        check(m.px.keys().empty(), "«seguir el rasgo» limpia las claves clavadas de X");
        check(m.py.keys().empty(), "«seguir el rasgo» limpia las claves clavadas de Y");
        // Las muestras también se van al cambiar el interruptor ✓: el
        // interruptor es dueño de los datos del seguimiento ✓ (al apagar, el
        // seguimiento ya no aplica ✓; al encender, la máscara no debe
        // moverse con una medición vieja mientras el análisis corre ✗ — las
        // muestras nuevas las deja el rastreador ✓).
        m.track.push_back({0, 5.f, 5.f});
        setMaskFollow(m, false);
        check(!m.followsTrack, "«seguir el rasgo» apagado apaga el interruptor");
        check(m.px.keys().empty(), "apagarlo deja las claves limpias");
        check(m.track.empty(), "apagarlo descarta las muestras medidas");
    }

    // ── «Quitar el seguimiento»: todo limpio ────────────────────────────────
    {
        Mask m = makeMask();
        m.followsTrack = true;
        m.px.setKey(0, 12.f);
        m.py.setKey(0, -3.f);
        m.track.push_back({0, 5.f, 5.f});
        m.track.push_back({1'000'000, 9.f, 9.f});
        clearMaskTrack(m);
        check(!m.followsTrack, "«quitar el seguimiento» apaga el interruptor");
        check(m.track.empty(), "«quitar el seguimiento» borra las muestras medidas");
        check(m.px.keys().empty(), "«quitar el seguimiento» borra las claves clavadas de X");
        check(m.py.keys().empty(), "«quitar el seguimiento» borra las claves clavadas de Y");
        float x = 99.f, y = 99.f;
        maskOffsetAt(m, 500'000, x, y);
        near(x, 0.0, 1e-6, "tras quitar el seguimiento, la máscara no se mueve");
        near(y, 0.0, 1e-6, "tras quitar el seguimiento, la máscara no se mueve");
    }

    // ── El desplazamiento medido, punto por punto ───────────────────────────
    {
        // Un rasgo que se va 8 px por fotograma a 25 fps (40 ms por fotograma).
        Mask m = makeMask();
        m.followsTrack = true;
        for (int i = 0; i <= 10; ++i)
            m.track.push_back({TimeUs(i) * 40'000, float(i) * 8.f, 0.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 200'000, x, y);   // fotograma 5
        near(x, 40.0, 1e-3, "el rasgo lleva 5 fotogramas de desplazamiento");
        near(y, 0.0, 1e-4, "el rasgo no se mueve en Y");
        maskOffsetAt(m, 380'000, x, y);   // entre los fotogramas 9 y 10
        near(x, 76.0, 1e-2, "entre fotogramas, la interpolación es lineal");
    }

    // ── LA PRODUCCIÓN: lo que hace el rastreador, paso a paso ──────────────
    {
        // El tracker mide el desplazamiento del rasgo en NDC del LIENZO ✓
        // (donde 1 es la mitad del ancho ✓) y la máscara vive en PÍXELES DE
        // COMPOSICIÓN ✓: la conversión es la del núcleo ✓ (un solo idioma ✓,
        // el que usan el rastreador, el modelo y el renderizador ✓).
        const int compW = 1920, compH = 1080;
        const float srcW = 1920.f;         // la fuente llena el lienzo ✓
        const float pxPorFrame = 10.f;     // el rasgo se va 10 px por fotograma ✓
        const float dNdc = 2.f * pxPorFrame / srcW;   // el Δ de un fotograma, en NDC ✓
        // El rastreador entrega el valor DE CLAVAR (−Δ acumulado ✓) y la
        // máscara toma el NEGATIVO ✓ (lo que hace preview_worker_tracks.cpp ✓).
        // Al principio del clip no hay desplazamiento ✓ (la máscara se dibujó
        // donde estaba el rasgo ✓): la primera muestra vale 0 ✓.
        const float vxPinarT0 = 0.f;
        const float vxPinarT1 = -25.f * dNdc;         // 25 fotogramas clavados ✓
        Mask m = makeMask();
        setMaskFollow(m, true);                       // el interruptor ✓
        m.track.push_back({0, trackNdcToCompPx(-vxPinarT0, compW), 0.f});
        m.track.push_back({1'000'000, trackNdcToCompPx(-vxPinarT1, compW), 0.f});
        float x = 0.f, y = 0.f;
        maskOffsetAt(m, 0, x, y);
        near(x, 0.0, 1e-4, "la producción: en el primer fotograma la máscara sigue donde se dibujó");
        maskOffsetAt(m, 1'000'000, x, y);
        near(x, 250.0, 1e-2, "la producción: en un segundo la máscara se ha ido 250 px (25 fotogramas)");
        near(y, 0.0, 1e-4, "la producción: en Y no hay movimiento");
        // La conversión: la mitad del ancho del lienzo es 1 en NDC ✓.
        near(trackNdcToCompPx(1.f, 1920), 960.0, 1e-3, "la conversión NDC → px de la composición");
        near(trackNdcToCompPx(1.f, 1080), 540.0, 1e-3, "la conversión NDC → px de la composición (alto)");
    }

    // ── EL GUARDADO: la rotoscopia sobrevive al proyecto ───────────────────
    {
        Timeline tl;
        const TrackId tr = tl.addVideoTrack();
        auto c = std::make_unique<Clip>();
        c->sourceType = SourceType::Video;
        c->sourceId = 1;
        c->start = 0;
        c->duration = 5'000'000;
        Mask mk = makeMask();
        setMaskFollow(mk, true);
        mk.track.push_back({0, 0.f, 0.f});
        mk.track.push_back({1'000'000, 12.5f, -4.25f});
        c->masks.push_back(std::move(mk));
        check(tl.addClip(tr, std::move(c)) != nullptr, "la máscara se cuelga del clip");

        const std::string text = toJson(tl);
        check(text.find("\"followsTrack\"") != std::string::npos, "el interruptor se guarda en el proyecto");
        check(text.find("\"track\"") != std::string::npos, "las muestras se guardan en el proyecto");
        std::unique_ptr<Timeline> back;
        try { back = fromJson(text, nullptr); }
        catch (const std::exception& e) { std::printf("    excepción: %s\n", e.what()); }
        check(back != nullptr, "el proyecto vuelve a leerse");
        if (back && !back->videoTracks().empty() && !back->videoTracks()[tr]->clips_.empty()) {
            const Clip& leido = *back->videoTracks()[tr]->clips_[0];
            check(leido.masks.size() == 1, "la máscara vuelve del proyecto");
            if (leido.masks.size() == 1) {
                const Mask& lm = leido.masks[0];
                check(lm.followsTrack, "el interruptor vuelve del proyecto");
                check(lm.track.size() == 2, "las muestras vuelven del proyecto");
                if (lm.track.size() == 2) {
                    near(double(lm.track[1].t), 1'000'000.0, 1.0, "el tiempo de la muestra vuelve (µs)");
                    near(lm.track[1].x, 12.5, 1e-4, "el desplazamiento X de la muestra vuelve");
                    near(lm.track[1].y, -4.25, 1e-4, "el desplazamiento Y de la muestra vuelve");
                }
                float x = 0.f, y = 0.f;
                maskOffsetAt(lm, 1'000'000, x, y);
                near(x, 12.5, 1e-4, "la máscara leída sigue al rasgo");
            }
        }
    }

    std::printf("rotoscope: %d comprobaciones, %d fallos\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
