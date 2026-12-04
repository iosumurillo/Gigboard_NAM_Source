---
name: embedded-audio-re-engineering
description: Protocolo avanzado de ingeniería inversa, hijacking de audio DSP (NAM, biquads, trampolines ELF, clonación lazy de vtables en .bss), creación de suites multi-pedal aditivas (aliasing OOB-safe, binding ProxyParam multi-motor, despacho multicategoría, polaridad bypass, salida estéreo en grafo de audio, LFOs/Tri-Stereo/Tape/2290/BBD/compresor BUS-FET-SYM), telemetría de memoria en tiempo real, manipulación de recursos Qt/QML/RCC con padding exacto, validación DSP host ASan/UBSan y empaquetado seguro de firmware embebido (FIT, ext4, SFX).
---

# Embedded Audio & Firmware Reverse Engineering Protocol

Esta skill proporciona la metodología, algoritmos y técnicas para reverse engineering, inyección de DSP en tiempo real (Neural Amp Modeler, filtros biquad), telemetría de punteros de memoria, manipulación de interfaces Qt/QML y empaquetado seguro de firmware en dispositivos de audio embebidos basados en Linux y arquitecturas ARM.

---

## 1. Arquitectura de Inyección y Secuestro Binario (ELF Hijack)

### A. Secuestro de VTable en Motores de Audio
1. **Localización de la VTable:**
   - Desensamblar el binario objetivo (`objdump -d`, IDA, Ghidra).
   - Identificar las clases derivadas del procesador de audio (ej. `AmpCab::process`, `StompBox::process`).
   - Ubicar el offset del método de procesado en la tabla virtual (típicamente slot 7 u 8).
2. **Trampolín Hook (32 bytes ARM):**
   - Escribir un trampolín de código máquina en una sección con permisos de ejecución (`.text` o relleno de ceros al final de segmento).
   - El trampolín debe leer la dirección de la función hook desde un `hook_slot` en memoria (`.data`/`.bss`), preservar los argumentos de registro (`r0` a `r3`) y saltar mediante `bx` o `ldr pc`.
   - Modificar la entrada en la VTable objetivo para que apunte a la dirección virtual (`vaddr`) del trampolín.
3. **Puntos de Enlace Dinámicos (`LD_PRELOAD`):**
   - El hook se compila como biblioteca compartida (`.so`) inyectada mediante `/etc/ld.so.preload` o scripts de arranque.
   - En su constructor (`__attribute__((constructor))`), el módulo inyectado escribe la dirección de su función `my_process()` en el `hook_slot`.

---

## 2. Telemetría de Memoria y Mapeo de Parámetros (`this_`)

Para mapear parámetros de UI a estructuras internas de C++ sin código fuente:

1. **Dumping de Memoria en Vivo:**
   - Dentro del hook interceptor de `process(void* this_, float** in, float** out, int frames)`, volcar periódicamente o bajo demanda un rango de memoria alrededor del puntero de instancia `this_`:
     ```cpp
     // Rango de inspección en bytes (ej. +0x0250 a +0x0300 y +0x94e0 a +0x95d0)
     uint32_t val = *(uint32_t*)((uint8_t*)this_ + offset);
     float fval = *(float*)((uint8_t*)this_ + offset);
     ```
2. **Procedimiento de Calibración:**
   - Mover un único potenciómetro o switch en la pantalla táctil / hardware.
   - Comparar el dump de memoria antes y después.
   - Identificar:
     - El offset exacto en bytes respecto a `this_`.
     - El tipo de dato (`float` normalizado 0.0..1.0, entero, booleano de 1 byte).
     - El estado del switch de Bypass (`0` = activo, `!= 0` = bypass).

---

## 3. Procesado DSP en Tiempo Real y Cero Latencia

### A. Inferencia Neuronal (NAM - Neural Amp Modeler)
- **Optimización NEON:** Compilar los bucles de convolución y activación con flags vectoriales para arquitectura RK3288 (Cortex-A17): `-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -ffast-math`.
- **Transición Silenciosa (Duck & Switch):**
  - Nunca cambiar de puntero de red neuronal en caliente de forma discontinua.
  - Aplicar una rampa de fundido cruzado matemática de coseno elevado (*raised-cosine*) de 50 a 100 ms:
    $$g_{\text{fadeout}}(t) = 0.5 \cdot (1 + \cos(\pi t / T)), \quad g_{\text{fadein}}(t) = 1 - g_{\text{fadeout}}(t)$$
  - Elimina clics, zumbidos y picos DC durante la selección de presets.

### B. Ecualización Activa y Filtros Biquad (Audio EQ Cookbook)
- **Filtro Paso Altos (HPF / Tight Cut):**
  - Frecuencia recomendada para recorte de subgraves antes de saturación: **150 Hz** ($Q = 0.707$).
  - Elimina retumbes y lodo en afinaciones graves sin alterar el cuerpo.
- **Ecualizador Activo Post-Inferencia:**
  - **Bass:** Low-Shelf a 100 Hz ($\pm 12\text{ dB}$).
  - **Mid:** Peaking Bell a 750 Hz, $Q = 1.0$ ($\pm 12\text{ dB}$).
  - **Treble:** High-Shelf a 3500 Hz ($\pm 12\text{ dB}$).
  - **Presence:** High-Shelf a 6000 Hz ($\pm 10\text{ dB}$).
- **Bypass Automático por Cero Ganancia:**
  - Si $|\text{gain\_db}| < 0.05\text{ dB}$ (potenciómetro en 50%), omitir el cálculo matemático del biquad para ahorrar CPU y mantener la fase absolutamente plana.

### C. Bypass / Dry Passthrough
- Al detectar la bandera de bypass (`is_bypassed != 0`), copiar inmediatamente `memcpy(out[ch], in[ch], frames * sizeof(float))` evitando cualquier consumo de CPU en inferencia.

---

## 4. Manipulación de Recursos Qt / QML / RCC

### A. Inyección de Imágenes con Padding Exacto (PNG `paDd`)
Para reemplazar imágenes PNG en binarios compilados sin alterar el árbol de offsets de Qt RCC:
1. Redimensionar la imagen a las dimensiones esperadas por la interfaz (ej. 64x64 o 128x128).
2. Asegurar que el archivo PNG tenga el tamaño exacto en bytes para no romper los punteros de offset en el binario.
3. **Estrategia Preferida: Inyección ext4 Escalable:**
   - Para nuevas pedales, utilizar la inyección de archivos en el sistema de archivos ext4 en lugar de parches binarios fijos.
   - Ruta de destino: `/usr/Evil/<Name>.png`.
   - Permisos: `0644`.
   - Implementación: Utilizar `nam_ext4_inject()` para escribir el archivo directamente en el sistema de archivos del dispositivo durante el arranque o actualización.
   - Ventaja: Permite artefactos de alta resolución y formatos modernos sin riesgo de corrupción de offsets en el ELF.
4. **Fallback: Slots RCC Fijos:**
   - Si la inyección ext4 no es viable, mantener los slots PNG fijos de tamaño limitado en el binario Qt RCC, asegurando el padding exacto.

---

## 5. Suites Multi-Pedal Aditivas y Despacho Veneer

### A. Arquitectura Veneer + Shared-Library Dispatch
Para escalar de 6 a 11+ pedales (FX_ID 168..178 / ModFac 92..102) sin crecimiento adicional en el ELF code cave:
1. **Patrón de Diseño:**
   - **Veneer Table:** Una tabla de ~780 bytes embebida directamente en el ELF code cave.
   - **Dispatch Slot:** Un único slot en memoria `.bss` que actúa como puntero base.
   - **Target Library:** La función de despacho real reside en `libnam_hook.so` (o `fx_dispatch_11.S`).
2. **Mecanismo de Enlace:**
   - El Veneer en el ELF contiene saltos indirectos a través del slot `.bss`.
   - El slot `.bss` apunta a `+0x60` relativo a la base de `g_fx_dispatch_table` en la biblioteca compartida.
   - Esto permite que la lógica de selección de efectos se ejecute en la librería externa, manteniendo el código del ELF estático y pequeño.
3. **Escalabilidad:**
   - El sistema soporta hasta 11 efectos simultáneos en la cadena de efectos (FX_ID 168 a 178).
   - Los identificadores de módulo (ModFac) van de 92 a 102.
   - El crecimiento del código ELF es nulo (ZERO additional ELF code cave growth) independientemente del número de pedales activas.

### B. Puntos de Control de Límites (Bounds Check)
Existen 3 sitios críticos de verificación de límites que deben ser monitoreados o parcheados para evitar desbordamientos de buffer en suites multi-pedal:
- **Site 1:** `0x3ed6c8`
- **Site 2:** `0x3ee718`
- **Site 3:** `0x3ef698`
- **Fórmula de Cálculo:** El valor de control para cada sitio se calcula mediante la fórmula: `0xa2 + NUM_FX`, donde `NUM_FX` es el número de efectos activos en la cadena.

---

## 6. Resolución de I/O Estéreo y ABI de Efectos

### A. ABI `resolve_fx_stereo_io`
La resolución de entrada/salida estéreo para efectos específicos requiere manipulación precisa de offsets y banderas:
1. **Bypass Invertido (+0x26b):**
   - En el Cab stock, la lógica de bypass está invertida: `1 = On`, `0 = Bypass`.
   - Asegurar que el hook interprete correctamente esta inversión antes de activar el procesamiento.
2. **Trails (+0x2be):**
   - Offset para acceder a los datos de cola (trails) del efecto.
3. **Bus Estéreo Alternativo (+0x2bf):**
   - Utilizar la bandera `*flags & 0x04000000` para determinar si se debe utilizar el bus estéreo alternativo.
   - Si la bandera está establecida, redirigir la salida al bus correspondiente para mantener la coherencia estéreo.

---

## 7. Estudio de Reverb y Gestión de Instancias

### A. Arquitectura de Reverb
Implementación de 5 reverberaciones de estudio utilizando la clase base `ReverbInstanceBase<FxT>`:
1. **Pool de Instancias:** Uso de `InstancePool` para gestionar la memoria de múltiples reverberaciones simultáneas.
2. **Fade-In:** Implementación de fade-in de 64 frames para transiciones suaves.
3. **Trails:** Gestión de colas de reverberación para efectos de cola.
4. **Tipos de Reverb:**
   - Plate
   - Hall
   - Room
   - Chamber
   - CustomIR

### B. Puntos de Menú de Categoría UI
Los 7 sitios de empuje del menú de categorías de UI para la selección de efectos:
- **CustomIR:** `0x059c14`
- **Distortion:** `0x059d88`
- **Eq/Dynamics:** `0x059e7c`
- **Modulation:** `0x05a048`
- **Reverb/Delay:** `0x05a194`
- **Expression:** `0x05a274`
- **Unreleased:** `0x05a2b8`

---

## 8. Validación y Empaquetado

### A. Validación DSP Host
- Utilizar ASan (AddressSanitizer) y UBSan (UndefinedBehaviorSanitizer) para validar la integridad del código inyectado y detectar desbordamientos o accesos inválidos en tiempo de ejecución.

### B. Empaquetado de Firmware
- **Formato FIT:** Para imágenes de firmware estándar.
- **Formato ext4:** Para sistemas de archivos con inyección de recursos.
- **Formato SFX:** Para archivos de sonido y efectos.
- Asegurar la integridad de la firma y la compatibilidad con el bootloader del dispositivo.
