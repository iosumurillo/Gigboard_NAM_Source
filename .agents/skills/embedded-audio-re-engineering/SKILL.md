---
name: embedded-audio-re-engineering
description: Protocolo avanzado de ingeniería inversa, hijacking de audio DSP (NAM, biquads, trampolines ELF, vtables), creación de efectos aditivos completos (clonación de vtables, binding ProxyParam, polaridad bypass, salida estéreo en grafo de audio, LFOs/multi-tap/sub-octava), telemetría de memoria en tiempo real, manipulación de recursos Qt/QML/RCC con padding exacto, validación DSP host ASan/UBSan y empaquetado seguro de firmware embebido (FIT, ext4, SFX).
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
- **Optimización NEON:** Compilar los bucles de convolución y activación con flags vectoriales: `-mcpu=cortex-a9 -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -ffast-math`.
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
1. Redimensionar la imagen a las dimensiones esperadas por la interfaz (ej. 286x442 para pedales, 290x119 para amplificadores).
2. Cuantizar la paleta a 8 bits (o RGB) para que el tamaño comprimido sea menor que el original (`len(new_png) <= len(orig_png) - 12`).
3. Insertar un chunk ancillary personalizado `paDd` antes del chunk `IEND`:
   ```python
   iend_pos = png.rfind(b'IEND') - 4
   payload = b'\x00' * (target_len - len(png) - 12)
   crc = zlib.crc32(b'paDd' + payload) & 0xffffffff
   padded_png = png[:iend_pos] + struct.pack('>I', len(payload)) + b'paDd' + payload + struct.pack('>I', crc) + png[iend_pos:]
   assert len(padded_png) == target_len
   ```
4. El decodificador estándar de PNG/Qt ignora los chunks `paDd` (de tipo ancillary) y descomprime la imagen sin fallos de checksum.

### B. Descompresión y Re-compresión Exacta de QML
1. Extraer el bloque comprimido con zlib (`0x78 0x9c`).
2. Descomprimir e introducir los cambios de bindings o rutas.
3. Para mantener el tamaño comprimido exacto al byte original (y en recursos cuyo encabezado de longitud descomprimida de 4 bytes BE en Qt RCC permanece fuera del parche, **también el tamaño descomprimido exacto**):
   - Si el payload incluye su propio prefijo de 4 bytes BE (`len(raw)`), actualizar dicho prefijo y ajustar un comentario `/* ... */` con semillas pseudoaleatorias hasta igualar `target_comp`.
   - Si el prefijo de 4 bytes BE es externo al blob (ej. `ActiveStomp.qml` en `0x1852310`, `raw=15288 B`, `z=2735 B`): recortar comentarios/espacios redundantes preservando el encabezado que busquen los verificadores, calcular `budget = target_raw_len - len(base) - 6`, rellenar con `\n/*` + `k` caracteres ASCII aleatorios de alta entropía (sin `*/`) + `(budget - k)` espacios + `*/\n`, y hacer búsqueda binaria sobre `k` (y barrido de semilla) hasta que **simultáneamente** `len(raw) == target_raw_len` y `len(zlib.compress(raw, level)) == target_comp`. Si no, `qUncompress()` rechazará la descompresión.
4. Invalidar el bytecode precompilado de Qt Quick Compiler (QV4) alterando la firma mágica (`qv4cdata` $\to$ `qv4xdata`) o el nombre del archivo registrado (`/ActiveStomp` $\to$ `/XctiveStomp`), forzando a Qt a recompilar el archivo QML modificado desde el árbol RCC en tiempo de arranque.

### C. Mapeo de Nombres en QML y Reutilización de Slots PNG Libres
- Si se renombra o añade un efecto en la base de datos o binario sin su `.png` homónimo en Qt RCC (`"Wake Chorus.png"`), QML lanzará `Image.Error`.
- Para darle su propio artwork sin pisar pedales de fábrica (`Chorus.png`), localizar un slot libre/sin uso en el árbol RCC (p. ej. el fallback de error `Other.png`), inyectar ahí el PNG `286x442` con esquinas redondeadas transparentes vía chunk `paDd`, y encadenar `.replace(...)` tanto en la cadena de señal (`ActiveStomp.qml`) como en el preview (`BlockDetails.qml`):
  ```qml
  source: "../../Pages/ModuleEditors/img/" + signalChainModule.typeProp.translator.string.replace(" 2", "").replace("Wake Chorus", "Other") + ".png"
  ```

---

## 5. Empaquetado Seguro de Firmware

### A. Verificación y Modificación de Imágenes FIT / ext4
1. Extraer la partición raíz ext4 comprimida con XZ (`rootfs.xz`).
2. Modificar binarios y scripts en el sistema ext4 manteniendo la integridad de inodos y permisos (`chmod 755`).
3. Re-comprimir con `xz -9e --check=crc32` asegurando coherencia con los parámetros del bootloader U-Boot.
4. Generar el nuevo contenedor FIT (`mkimage -f update.its Update.img`).

### B. Stripping de Firma Authenticode en Ejecutables SFX de Windows
1. Los instaladores basados en 7-Zip SFX verifican el final del archivo contra la tabla de certificados de Windows Authenticode.
2. Al sustituir el archivo `Update.img` interno, el nuevo payload 7z cambia de tamaño y hash.
3. Para evitar que el ejecutable falle al descomprimirse en Windows:
   - Localizar el `IMAGE_DATA_DIRECTORY[IMAGE_DIRECTORY_ENTRY_SECURITY]` en el encabezado PE Optional Header (offset `opt_header + 96` en PE32 o `opt_header + 128` en PE32+).
   - Sobrescribir con 8 ceros `0x00` tanto el RVA como el tamaño de la tabla de certificados.
   - Reensamblar el archivo ejecutable concatenando el prefijo SFX modificado con el nuevo archivo `.7z` generado en orden estricto de ficheros.
   - Validar con `7z t <executable.exe>` para confirmar que la extracción devuelve `Everything is Ok`.

---

## 6. Creación de Efectos Aditivos Completos (Custom FX End-to-End)

Para añadir un pedal de efecto completamente nuevo sin sustituir ninguno de fábrica:

1. **Clonación de plantilla y prefijo Itanium ABI (36 bytes):**
   - Clonar las vtables `DSPModule<T>` y `Engine` copiando los **36 bytes negativos completos `[-9..-1]`** (8 ceros + RTTI `typeinfo*`), nunca solo 8 bytes, porque las rutinas de liberación (`unref`) leen `[vtable - 36]`.
   - Aislar el puntero `DSPModule*` en `.bss` **por instancia de `DSPRegistry`** (`{owner_sl, mod_ptr}`): los sistemas con doble motor instancian dos registros separados.
2. **Despacho en menús, fábrica y binding `ProxyParam`:**
   - Añadir el caso en la factoría (`ModFac`), los bucles de registro (`DSPRegistry`, ajustando el índice enum `"NoAction"`), la lista de categoría, tablas de nombres/tags/QML/UI (`resolve_fx_ui_desc` para renombrar perillas) y guardas de selección de slot en tiempo de ejecución.
   - Usar un `std::vector<ProxyParam*>` **dedicado en `.bss`** (no reutilizar el de otro FX), proteger cualquier colisión en el array de `ParamGroup*` (ej. guardar/restaurar `'Input'` en el slot `168`), y enganchar el epílogo de `selectActiveEngine` para enlazar `[proxy + 120]` en el arranque y en cada cambio de rig; sin eso los controles aparecen vacíos e inhabilitados.
3. **Contrato exacto de audio (`process()`): polaridad, in-place y `*flags`:**
   - Verificar en desensamblado si `+0x26b` es **bypass** (`0 = ACTIVO`, `!= 0 = BYPASS`). Leer entradas antes de escribir salidas (`in-place safe`).
   - En bloques mono/estéreo $\to$ estéreo real, actualizar los bits de conteo de canales en `*flags` (`*flags = (*flags & ~0x00ff0000u) | 0x00020000u`) y respetar buses alternativos (`trails`/paralelo) si aplica.
4. **Arquitectura DSP en tiempo real y verificación host ASan/UBSan:**
   - Sin heap ni mutexes en audio; estado por instancia (`InstancePool`), suavizado 1-polo (`~25 Hz`), rampa anti-clic (`~64` muestras), filtro anti-denormales y mezcla de potencia constante.
   - Para chorus/modulación orgánicos: búfer circular compartido + Hermite cúbica, retardos base primos/áureos (`6–28 ms`), múltiples LFOs híbridos seno-triángulo de ratios no enteros en parejas `+1/-1`, coloración BBD (`100 Hz – 5.8 kHz` + `tanh`) y, para sub-octava `-1 oct` sin artefactos granulares, divisor analógico flip-flop con histéresis + envolvente + LPF resonante (`~350 Hz`).
   - **Obligatorio antes de compilar ARM:** probar en host con `-fsanitize=address,undefined` a `44.1 / 48 / 96 kHz` (bypass, `Mix=0`, conversión mono$\to$estéreo, análisis DFT espectral de octava/filtros y equivalencia bit a bit `in-place`).

