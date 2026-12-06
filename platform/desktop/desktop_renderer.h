// ESCRITORIO: mini-motor de dibujo. Une VulkanContext + catálogo de efectos +
// FrameRenderer y entrega fotogramas de una línea de tiempo cuyas fuentes son
// imágenes subidas a la GPU. Es el andamio de la etapa 2: cuando el Engine
// completo compile en escritorio (etapas 3 y 4), lo sustituye.
#pragma once
#include "../../render/frame_renderer.h"
#include "../../render/effects/catalog.h"
#include "gpu_transfer.h"
#include "video_source.h"
#include "decode_pipeline.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dcore::desktop {

class DesktopRenderer {
public:
    // assetsDir: carpeta que contiene "shaders/*.spv". w/h: tamaño del lienzo.
    bool init(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h);
    // Segundo dibujante de OTRO tamaño (exportar a 1080p o 4K mientras la
    // vista previa es de 720p) que comparte las fuentes de `from`: mismas
    // imágenes en la GPU y la misma tubería de decodificación (y su caché).
    // Puede ser de OTRO HILO que `from` (el de la cola de exportación): los
    // dos dibujan con la misma GPU y se pasan el relevo fotograma a fotograma
    // (GpuGate en el motor) y los envíos los serializa VulkanContext. `from`
    // debe vivir más que éste.
    bool initShared(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h, DesktopRenderer& from);
    // El dibujo de la EXPORTACIÓN (fase A2): como initShared, comparte con
    // `from` las IMÁGENES ya subidas (las mismas texturas en la GPU, sin
    // duplicar memoria ✓) y los generadores de fuentes (títulos y formas),
    // pero abre SU TUBERÍA DE DECODIFICACIÓN PROPIA y abre en ella los
    // archivos ORIGINALES que llegan en `videos` (SourceId → ruta). Así el
    // visor sigue leyendo sus PROXIES mientras la exportación lee el original
    // A LA VEZ ✓ (hoy, con la misma tubería, el cambio de archivo ocurría en
    // los límites de la exportación y el visor se quedaba sin proxy; si los
    // dos necesitaran precisiones distintas — espacio flotante — el último
    // que pedía ganaba ✗, tapado por el visor congelado). Corre una vez, en
    // el hilo del motor, antes de empezar a bombear.
    bool initExport(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h,
                    DesktopRenderer& from, const std::map<SourceId, std::string>& videosOriginales);
    void shutdown();
    // Cambia el tamaño del lienzo (otra proporción del proyecto): rehace solo
    // las imágenes de dibujo; fuentes, caché y texturas de clips se conservan.
    bool resize(uint32_t w, uint32_t h);
    bool recreate(uint32_t w, uint32_t h);
    // El espacio de trabajo flotante (RGBA16F): cambia el FORMATO de las
    // imágenes del compositor, así que hay que rehacer el dibujante.
    void setFloatWorkspace(bool on);
    bool floatWorkspace() const { return renderer_.floatWorkspace(); }
    // Nombre de la GPU en uso (la elige el motor: la mejor de la máquina).
    std::string gpuName() const { return renderer_.gpuName(); }

    // Registra una imagen RGBA8 (premultiplicada, fila superior primero) como
    // fuente. El id devuelto va en Clip::sourceId. 0 = error.
    SourceId addImage(const uint8_t* rgba, uint32_t w, uint32_t h);
    // Sustituye los píxeles de una imagen ya registrada (títulos mientras se escriben).
    bool replaceImage(SourceId id, const uint8_t* rgba, uint32_t w, uint32_t h);
    bool imageSize(SourceId id, uint32_t* w, uint32_t* h) const;
    // Reserva un id de fuente que no es imagen ni video (precomposiciones).
    SourceId allocateId() { return nextSource_++; }
    // Fuentes "anidadas" (precomposiciones): antes de grabar cada fotograma se
    // pide a `render` su imagen para cada clip visible; el dibujo la compone
    // como cualquier capa. `render` debe dejarla en SHADER_READ_ONLY.
    using NestedTest = std::function<bool(SourceId)>;
    using NestedRender = std::function<bool(SourceId, TimeUs local, uint32_t w, uint32_t h, SourceFrame* out)>;
    // Desenfoque de movimiento (capas con motionBlur): obturador en µs y muestras.
    void setMotionBlur(TimeUs shutterUs, int samples) { renderer_.setMotionBlur(shutterUs, samples); }
    void setSolo(std::vector<uint32_t> ids) { renderer_.setSolo(std::move(ids)); }
    void setBackground(float r, float g, float b, float a) { renderer_.setBackground(r, g, b, a); }
    // Curva de transferencia del proyecto (0 = sRGB, 1 = PQ, 2 = HLG): con PQ
    // o HLG el lienzo se convierte al espacio de la pantalla al mostrarlo.
    void setDisplayTransfer(int transfer) { renderer_.setDisplayTransfer(transfer); }
    // Destino de display de 16 bits (exportar a 10 bits con espacio flotante).
    void setWideDisplay(bool on) { renderer_.setWideDisplay(on); }
    void setNested(NestedTest isNested, NestedRender render) { isNested_ = std::move(isNested); nestedRender_ = std::move(render); }

    // Fuentes GENERADAS (títulos animados letra a letra, formas): la app da
    // una función que pinta el fotograma del instante `local` (tiempo dentro
    // del clip) a tamaño de lienzo, RGBA8 premultiplicado; se sube a la
    // textura del clip como un fotograma de video. Puede llamarse desde varios
    // hilos a la vez (una capa por hilo): la función debe ser reentrante.
    // Compartidas con initShared (exportar, precomposiciones).
    using Generator = std::function<bool(TimeUs local, uint32_t w, uint32_t h, std::vector<uint8_t>& rgba)>;
    // `timeVarying`: la imagen cambia con el instante (títulos letra a letra,
    // «Dibujar trazo»). Si es false, el fotograma pintado se reutiliza
    // aunque cambie el instante: una forma que solo se mueve con la
    // transformación de su capa no se vuelve a rasterizar (1,1 ms a 1080p con
    // QPainter, más la subida de 8 MB) en cada fotograma.
    void setGenerator(SourceId id, Generator g, bool timeVarying = true);   // g vacío = quitar
    bool isGenerator(SourceId id) const;
    // Invalida el caché de fotogramas de generadores (cuando cambia un parámetro 3D, cámara, luz o capa en pausa).
    void invalidateGenerators();

    // Fuentes de FORMAS: en vez de una imagen, la fuente lleva la FORMA (su
    // geometría y su estilo ✓). La rasteriza el dibujante en la GPU, con el
    // mismo renderizador de caminos que las máscaras ✓, a la resolución de SU
    // lienzo ✓ (la del visor o la de la exportación ✓). Así la forma sale
    // nítida al exportar ✓ y no hay que subir una imagen por fotograma ✓.
    //
    // La función recibe el instante DENTRO del clip (en µs) y el tamaño del
    // lienzo del dibujante que pregunta (px) ✓.
    using ShapeGenerator = std::function<bool(TimeUs local, uint32_t w, uint32_t h,
                                              std::vector<ShapeDraw>& out)>;
    using ClipShapeGenerator = std::function<bool(ClipId clipId, TimeUs local, uint32_t w, uint32_t h,
                                                  std::vector<ShapeDraw>& out)>;
    void setShapeGenerator(SourceId id, ShapeGenerator g);   // g vacío = quitar
    void setClipShapeGenerator(SourceId id, ClipShapeGenerator g);   // con clipId para animar por clip
    bool isShapeGenerator(SourceId id) const;

    // Fuentes 3D unificadas (mallas glTF/OBJ/primitivas evaluadas como Scene3DFrame en GPU).
    using Scene3DGenerator = std::function<bool(ClipId clipId, TimeUs local, uint32_t w, uint32_t h,
                                                Scene3DFrame& out)>;
    void setScene3DGenerator(SourceId id, Scene3DGenerator g); // g vacío = quitar
    bool isScene3DGenerator(SourceId id) const;

    // Abre un archivo de video como fuente. 0 = error (motivo en *error).
    // hardware=false fuerza el decodificado por software (pruebas).
    // gpuColor=false convierte el color en CPU (más lento; para comparar y pruebas).
    SourceId addVideo(const std::string& path, std::string* error, bool hardware = true, bool gpuColor = true);
    // Reabre UNA fuente ya existente contra la TUBERÍA PROPIA de este dibujante
    // (la de exportación): mismo SourceId del proyecto, su archivo ORIGINAL.
    bool adoptVideo(SourceId id, const std::string& path, std::string* error, bool hardware = true, bool gpuColor = true);
    // Datos del video registrado con ese id, o nullptr si no es un video.
    const VideoInfo* videoInfo(SourceId id) const;
    // Cambia el archivo de un video ya abierto (proxy ⇄ original): la fuente
    // se reabre con la ruta nueva y su caché (fotogramas del archivo viejo)
    // se pierde a propósito. Devuelve false si el archivo nuevo no abre.
    bool rebindVideoSource(SourceId id, const std::string& path, std::string* error);
    // ¿Hay rasterizador de caminos? (las máscaras vectoriales en la GPU ✓).
    bool hasPathRenderer() const { return renderer_.pathRendererReady(); }
    bool hasMeshRenderer() const { return renderer_.meshRendererReady(); }
    // Las máscaras vectoriales de una capa, en orden, como caminos con su
    // estilo: las dibuja, refina y combina el dibujante en la GPU ✓.
    void setClipMaskPaths(ClipId clip, std::vector<GpuMask> masks) {
        renderer_.setClipMaskPaths(clip, std::move(masks));
    }
    void removeClipMask(ClipId clip) { renderer_.removeClipMask(clip); }
    // Totales de todos los videos: fotogramas decodificados y saltos.
    void videoStats(uint64_t* decoded, uint64_t* seeks) const;
    // Estado de la tubería de decodificación (caché, lectores, precarga).
    PipelineStats pipelineStats() const;
    // Arrastre del cabezal: si un fotograma no está en caché, se muestra el más
    // cercano que sí esté (hasta 3 s) en vez de decodificar desde el clave.
    // tookShortcut() dice si el último dibujo usó alguno (hay que repetirlo exacto).
    void setScrubbing(bool on) { scrubbing_ = on; }
    bool tookShortcut() { const bool a = shortcut_; shortcut_ = false; return a; }

    // Pide a los hilos de precarga lo que hará falta pronto alrededor de `t`:
    // reproduciendo, los próximos segundos (incluido el principio del clip
    // siguiente antes del corte); en pausa, un poco antes y después del cabezal.
    // Barato: llamar tras cada fotograma.
    void prefetch(const Timeline& tl, TimeUs t, bool playing);

    // Dibuja el instante t y lo envía a la GPU. Devuelve el valor de la línea
    // de sincronía que quedará señalado al terminar (0 si falló).
    uint64_t render(const Timeline& tl, TimeUs t);
    // Bloquea hasta que la GPU termine ese fotograma.
    bool wait(uint64_t value);

    GpuImage& target() { return renderer_.target(); }
    GpuImage& workspaceTarget() { return renderer_.workspaceTarget(); }
    // La máscara vectorial de una capa (el medio con el camino dibujado ✓).
    void setClipMask(ClipId clip, SourceId src) { renderer_.setClipMask(clip, src); }
    TimelineSync& sync() { return sync_; }
    uint32_t width() const { return renderer_.width(); }
    uint32_t height() const { return renderer_.height(); }

private:
    void reclaim(bool block);

    VulkanContext* ctx_ = nullptr;
    AAssetManager assets_;
    TimelineSync sync_;
    DescriptorPool pool_;
    FrameRenderer renderer_;
    SourceProvider provider_;
    struct Source { GpuImage image; uint32_t w = 0, h = 0; };
    // Las fuentes de imagen se comparten con initShared/initExport y las
    // LEEN los dos hilos de dibujo mientras el del motor las escribe (sustituir
    // la imagen de un título mientras se escribe p. ej.): el mapa lleva su
    // candado. Insertar o sustituir no invalida lo que ya se leyó.
    struct SourceSet {
        mutable std::mutex mtx;
        std::unordered_map<SourceId, Source> map;
    };
    std::shared_ptr<SourceSet> sources_;   // compartidas con initShared/initExport
    struct Generators {
        mutable std::mutex mtx;
        struct Entry { std::shared_ptr<const Generator> fn; uint64_t version; bool timeVarying; };
        std::unordered_map<SourceId, Entry> map;
        // Las fuentes de FORMA (la geometría, no una imagen ✓).
        struct ShapeEntry {
            std::shared_ptr<const ShapeGenerator> fn;
            std::shared_ptr<const ClipShapeGenerator> clipFn;
        };
        std::unordered_map<SourceId, ShapeEntry> shapes;
        // Las fuentes 3D GPU (escena 3D unificada).
        struct Scene3DEntry { std::shared_ptr<const Scene3DGenerator> fn; };
        std::unordered_map<SourceId, Scene3DEntry> scenes3d;
        uint64_t nextVersion = 1;
        std::atomic<uint64_t> epoch{1};
    };
    std::shared_ptr<Generators> generators_ = std::make_shared<Generators>();
    // Los fotogramas salen de la tubería (caché + lectores + precarga). Cada
    // CLIP tiene su textura: dos clips del mismo archivo visibles a la vez (un
    // corte con transición, el mismo video en dos capas) ya no se pisan.
    // El proveedor puede llamarse desde varios hilos a la vez (uno por capa):
    // cada textura tiene su cerrojo y las subidas a la GPU comparten otro.
    struct ClipTex {
        StreamTexture texture; YuvTexture yuv; bool showingYuv = false;
        FrameRef shown;                       // el fotograma que hay ahora en la textura
        std::mutex mtx;
        std::atomic<uint32_t> lastFrame{0};   // último fotograma de dibujo que la usó
        // fuente generada: qué hay pintado ahora (para no repintar en pausa)
        bool genValid = false; TimeUs genT = 0; uint32_t genW = 0, genH = 0; uint64_t genVer = 0; uint64_t genEpoch = 0;
    };
    ClipTex& clipTex(ClipId clip, SourceId src);
    void pruneClipTextures();
    std::shared_ptr<DecodePipeline> pipeline_;
    std::unordered_map<uint64_t, std::unique_ptr<ClipTex>> clipTex_;
    std::mutex clipTexMtx_;
    std::mutex uploadMtx_;
    NestedTest isNested_;
    NestedRender nestedRender_;
    std::unordered_map<ClipId, SourceFrame> nestedFrames_;   // del fotograma en curso, por clip
    SourceId nextSource_ = 1;
    std::vector<std::pair<VkCommandBuffer, uint64_t>> pending_; // en vuelo: se liberan al confirmarse
    std::atomic<uint32_t> frame_{0};   // lo leen los hilos del proveedor
    bool ready_ = false;
    bool scrubbing_ = false, shortcut_ = false;
    bool initCommon(VulkanContext& ctx, const std::string& assetsDir, uint32_t w, uint32_t h, bool setGlobalAssets);
    // Los dibujantes vivos en el proceso: los programas compartidos de los
    // efectos se liberan con el último. Es un ATÓMICO porque ahora los
    // dibujantes se crean desde dos hilos (el motor y la cola de
    // exportación ✓).
    inline static std::atomic<int> liveRenderers_{0};
};

// Imágenes de prueba generadas por código (RGBA8 premultiplicado).
std::vector<uint8_t> makeTestCard(uint32_t w, uint32_t h);      // carta de ajuste opaca
std::vector<uint8_t> makeOverlayBadge(uint32_t w, uint32_t h);  // insignia con transparencia

} // namespace dcore::desktop
