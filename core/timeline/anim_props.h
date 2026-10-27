#pragma once
// Las propiedades animables del clip: UNA tabla para nombre → Property<float>.
//
// Antes había dos listas a mano: EditSession::resolveAnimProps (escritorio) y
// Engine::resolveAnimProp (Android). Se separaron en silencio: el escritorio
// animaba el 3D, la escala uniforme, los fundidos y el sidechain, y Android
// no conocía esos nombres. Un proyecto, una orden MCP o una expresión que los
// usara funcionaba en una plataforma y no en la otra.
//
// Ahora los dos motores leen esta tabla (está en el núcleo, que es lo que
// comparten) y dcore_core_tests la recorre entera. Para añadir una propiedad
// animable basta con una fila aquí.
#include "clip.h"
#include <array>
#include <string_view>

namespace dcore {

struct AnimPropSpec {
    using Getter = Property<float>* (*)(Clip&);
    std::string_view name;
    Getter first;
    Getter second = nullptr;   // solo los alias que mueven dos propiedades ("scale")
    // Un alias no es una propiedad propia: no se repite al recorrer "todas".
    bool isAlias() const { return second != nullptr; }
};

// El orden es el de las listas de "todas las propiedades" (inspector, F9).
inline constexpr std::array<AnimPropSpec, 26> kAnimProps{{
    {"pos_x",        [](Clip& c) { return &c.px; }},
    {"pos_y",        [](Clip& c) { return &c.py; }},
    {"scale_x",      [](Clip& c) { return &c.sx; }},
    {"scale_y",      [](Clip& c) { return &c.sy; }},
    {"rotation",     [](Clip& c) { return &c.rot; }},
    {"opacity",      [](Clip& c) { return &c.opacity; }},
    {"anchor_x",     [](Clip& c) { return &c.ax; }},
    {"anchor_y",     [](Clip& c) { return &c.ay; }},
    // El 3D (fase 3): profundidad, pivote Z y orientación en los tres ejes.
    {"pos_z",        [](Clip& c) { return &c.layer3d.posZ; }},
    {"rot_x",        [](Clip& c) { return &c.layer3d.rotX; }},
    {"rot_y",        [](Clip& c) { return &c.layer3d.rotY; }},
    {"rot_z",        [](Clip& c) { return &c.layer3d.rotZ; }},
    {"anchor_z",     [](Clip& c) { return &c.layer3d.anchorZ; }},
    // Audio: las mismas Property<float> que mezcla AudioMixer.
    {"volume",       [](Clip& c) { return &c.volume; }},
    {"eq_low",       [](Clip& c) { return &c.eqLowDb; }},
    {"eq_mid",       [](Clip& c) { return &c.eqMidDb; }},
    {"eq_high",      [](Clip& c) { return &c.eqHighDb; }},
    {"pitch",        [](Clip& c) { return &c.pitchSemitones; }},
    {"reverb_room",  [](Clip& c) { return &c.reverbRoomSize; }},
    {"reverb_wet",   [](Clip& c) { return &c.reverbWetDry; }},
    {"gate_amount",  [](Clip& c) { return &c.noiseGateAmount; }},
    {"fade_in",      [](Clip& c) { return &c.audioFadeInMs; }},
    {"fade_out",     [](Clip& c) { return &c.audioFadeOutMs; }},
    {"duck_attack",  [](Clip& c) { return &c.duckAttackMs; }},
    {"duck_release", [](Clip& c) { return &c.duckReleaseMs; }},
    // Alias: la escala uniforme mueve X e Y a la vez.
    {"scale",        [](Clip& c) { return &c.sx; }, [](Clip& c) { return &c.sy; }},
}};

// O(n) sobre 26 filas: más rápido que un hash para cadenas tan cortas.
constexpr const AnimPropSpec* findAnimProp(std::string_view name) {
    for (const auto& s : kAnimProps)
        if (s.name == name) return &s;
    return nullptr;
}

} // namespace dcore
