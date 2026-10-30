# Vosk · el motor de voz de la transcripción

La transcripción de los subtítulos usa **Vosk**
(https://alphacephei.com/vosk/ · https://github.com/alphacep/vosk-api), un
reconocedor de voz que funciona **sin conexión**.

- **Licencia**: Apache-2.0 (la biblioteca y los modelos ✓).
- **Qué se distribuye aquí**: NADA. Ni la biblioteca ni los modelos vienen en
  el paquete ✓: la app los baja la primera vez que se usan, en la carpeta de
  datos del usuario ✓ (el modelo del idioma que elija ✓ y, en macOS, la
  biblioteca desde el propio repositorio de Vosk ✓).
- **Qué sí se distribuye**: el código que llama a la biblioteca (la carga
  dinámica ✓, los nombres de las funciones ✓ y la lista de los modelos ✓) y
  esta nota ✓.

El texto de la licencia Apache-2.0 está en
https://www.apache.org/licenses/LICENSE-2.0 y en el propio repositorio de
Vosk (`COPYING` ✓).

Los modelos de voz son datos, no código: cada uno es un archivo de la
comunidad (https://alphacephei.com/vosk/models ✓) con su propia licencia
(Apache-2.0 ✓ en la mayoría) ✓.
