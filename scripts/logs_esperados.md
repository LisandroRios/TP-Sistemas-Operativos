# Logs esperados por script — referencia de corrección propia

> Generado leyendo el código fuente real (no solo el enunciado) para saber, instrucción por
> instrucción, **qué módulo loguea qué y con qué valor concreto**. Antes de la tabla por script,
> las notas generales explican *por qué módulo* aparece cada log — esto es clave porque **no
> todas las instrucciones de memoria pasan por Kernel Memory**.

## Notas generales (aplican a todos los scripts)

### Quién loguea qué dirección física, y por qué

- **MOV_IN / MOV_OUT / COPY_MEM**: la CPU traduce la dirección lógica a física ella misma
  (`cpu/src/mmu.c: traducir_direccion`, usando la tabla de segmentos que le mandó Kernel Memory
  al pedir el contexto) y **habla directo con el Memory Stick** (`cpu/src/instrucciones.c:
  obtener_fd_memory_stick` + `ms_escribir`/`ms_leer`), sin pasar por Kernel Memory. Los opcodes
  `CPU_MEM_LEER`/`CPU_MEM_ESCRIBIR` que Kernel Memory sabe atender (`kernel_memory/src/cpu.c`)
  **nunca se emiten** desde la CPU — son código muerto. Para estas instrucciones **el único log de
  "Dirección Física" es el de la CPU** (`PID: <PID> - Acción: LEER/ESCRIBIR - Dirección Física:
  <DIR> - Valor: <VAL>`), más el de Memory Stick (`## Escritura/Lectura de <N> bytes`). **Kernel
  Memory no loguea nada de "Escritura/Lectura - Dir. Física" para estas instrucciones.**
- **STDIN / STDOUT**: el contenido viaja IO ⇄ Kernel Scheduler ⇄ Kernel Memory
  (`SCHED_MEM_ESCRIBIR` / `SCHED_MEM_LEER` en `kernel_memory/src/scheduler.c`). Acá sí aparece el
  log de Kernel Memory `## PID: <PID> - Escritura/Lectura - Dir. Física: <DIR> - Tamaño: <TAM>`.
  La CPU **no** interviene en la traducción de estas direcciones (Kernel Memory hace su propia
  cuenta `dir_logica / SEGMENT_MAX_SIZE`), así que no hay log de MMU de la CPU para STDIN/STDOUT.
- **Tamaño de dato en MOV_IN/MOV_OUT**: `AX/BX/CX/DX` son de 1 byte, `EAX/EBX/ECX/EDX/SI/DI/PC`
  son de 4 bytes (`es_registro_8bit`). Esto define el `Tamaño`/`Valor` en los logs y si una
  instrucción overflowea el segmento (seg fault).
- **PID de instancias repetidas**: cuando un script hace `INIT_PROC` varias veces del mismo hijo,
  el PID exacto de cada instancia depende del orden real de scheduling (contador global
  `nextPid`), no lo fijamos acá — se indica como "PID asignado en orden de creación".
- Formato exacto de logs, tal como está en el código (para grep):
  - CPU: `PID: %d - Ejecutando: <INSTR> - <PARAMS>`, `## MMU - Traduciendo dir. lógica...`,
    `## MMU - Dir. lógica %d -> Dir. física %d`, `PID: %d - Acción: <LEER/ESCRIBIR> - Dirección
    Física: %d - Valor: %d`, `## PID: %d - FETCH - Program Counter: %d`.
  - Kernel Memory: `## PID: %d - Proceso Creado`, `## PID: %d - Obtener instrucción: %d -
    Instrucción: %s`, `## PID: %d - Segmento Creado %d - Tamaño: %d`, `## PID: %d - Segmento
    Eliminado %d - Tamaño: %d`, `## PID: %d - Escritura/Lectura - Dir. Física: %d - Tamaño: %d`
    (solo STDIN/STDOUT).
  - Kernel Scheduler: `## (%d) Se crea el proceso - Estado: NEW`, `## (%i) Pasa del estado NEW al
    estado READY`, `## (%d) Pasa a estado READY`, `## (%i) Pasa del estado READY al estado EXEC`,
    `## (%d) Pasa del estado EXEC al estado BLOCK/READY/EXIT`, `## Mutex %s creado`, `## (%d) Toma
    el Mutex %s`, `## (%d) Libera el Mutex %s`, `## %d Cambio de prioridad: %d - %d`, `## (%d)
    Prioridad: %d - Desalojado por cola más prioritaria...`, `## (%d) - Desalojado por fin de
    quantum`, `## (%d) finalizó su ejecución con motivo de %s`.
  - Memory Stick: `## Escritura de %u bytes`, `## Lectura de %u bytes`.
  - IO: `## PID: %d - Inicio de IO`, `## PID: %d - Haciendo sleep por %d milisegundos.`, `## PID:
    %d - Ingrese %d caracteres:`, `## PID: %d - %s` (STDOUT), `## PID: %d - Fin de IO`.

---

## 1. `PLANI_MEM.prc` — foco principal (planificación + memoria)

Corre como proceso **standalone** (único uso real): 4 Memory Sticks de 16/32/64/128 bytes
(`memoryStick_memoria_*`), `SEGMENT_MAX_SIZE=128`, `ALLOCATION_STRATEGY=BEST` (o WORST). Memoria
total del sistema = 240 bytes. Total pico ocupado por el script en algún momento = 224 bytes
(cabe en 240; **no** cabría en la combinación "mediano_plazo" de 128 bytes totales — por eso el
script está pensado para la config `_memoria` de 4 sticks).

Se asume: **Kernel Memory recién arrancado, sin ningún otro proceso corriendo** (ver Paso 2 para
qué pasa si esto no se cumple).

| # | Instrucción | Segmento/dirección | Logs mínimos esperados (valores concretos) |
|---|---|---|---|
| 1 | `NOOP` | — | CPU: `Ejecutando: NOOP` |
| 2 | `MEM_ALLOC 0 64` | crea seg. 0, tam. 64 | KM: `Segmento Creado 0 - Tamaño: 64`. Único hueco [0,240) → **base asignada = 0** |
| 3-4 | `SET AX 64` / `SET DI 0` | — | CPU: `Ejecutando: SET - AX 64`, `Ejecutando: SET - DI 0` |
| 5 | `MOV_OUT AX` | lógica 0 → seg.0(base 0)+0 | CPU MMU: `Dir. lógica 0 -> Dir. física 0`. CPU: `Acción: ESCRIBIR - Dirección Física: 0 - Valor: 64`. Memory Stick (16 B, base 0): `Escritura de 1 bytes` |
| 6 | `MEM_ALLOC 1 32` | crea seg. 1, tam. 32 | KM: `Segmento Creado 1 - Tamaño: 32`. Hueco libre tras seg.0 = [64,240) → **base = 64** |
| 7-8 | `SET AX 65` / `SET DI 128` | — | ídem patrón |
| 9 | `MOV_OUT AX` | lógica 128 → seg.1(base 64)+0 | CPU MMU: `Dir. lógica 128 -> Dir. física 64`. CPU: `Acción: ESCRIBIR - Dirección Física: 64 - Valor: 65`. Memory Stick (64 B, base 48): `Escritura de 1 bytes` |
| 10 | `MEM_ALLOC 2 16` | crea seg. 2, tam. 16 | KM: `Segmento Creado 2 - Tamaño: 16`. Hueco libre = [96,240) → **base = 96** |
| 11-13 | `SET AX 66`/`SET DI 256`/`MOV_OUT AX` | lógica 256 → seg.2(base 96)+0 | MMU: `256 -> 96`. CPU: `Acción: ESCRIBIR - Dirección Física: 96 - Valor: 66`. Stick (64 B, base 48): `Escritura de 1 bytes` |
| 14 | `MEM_ALLOC 3 32` | crea seg. 3, tam. 32 | KM: `Segmento Creado 3 - Tamaño: 32`. Hueco = [112,240) → **base = 112** |
| 15-17 | `.../SET DI 384/MOV_OUT AX` | lógica 384 → seg.3(base 112)+0 | MMU: `384 -> 112`. CPU: `Dirección Física: 112 - Valor: 67`. Stick (128 B, base 112): `Escritura de 1 bytes` |
| 18 | `MEM_ALLOC 4 64` | crea seg. 4, tam. 64 | KM: `Segmento Creado 4 - Tamaño: 64`. Hueco = [144,240) → **base = 144** |
| 19-21 | `.../SET DI 512/MOV_OUT AX` | lógica 512 → seg.4(base 144)+0 | MMU: `512 -> 144`. CPU: `Dirección Física: 144 - Valor: 68`. Stick (128 B, base 112): `Escritura de 1 bytes` |
| 22 | `MEM_FREE 0` | libera seg. 0 (base 0, tam 64) | KM: `Segmento Eliminado 0 - Tamaño: 64`. Huecos libres pasan a ser [0,64) y [208,240) (no contiguos → **no se consolidan**, dos huecos separados) |
| 25 | `MEM_ALLOC 5 32` | crea seg. 5, tam. 32 | BEST fit: entre huecos de 64 y 32, elige el **más chico que entra** → hueco [208,240) (32) exacto → **base = 208**. KM: `Segmento Creado 5 - Tamaño: 32` |
| 26-28 | `.../SET DI 640/MOV_OUT AX` | lógica 640 → seg.5(base 208)+0 | MMU: `640 -> 208`. CPU: `Dirección Física: 208 - Valor: 69`. Stick (128 B, base 112): `Escritura de 1 bytes` |
| 29 | `MEM_ALLOC 6 48` | crea seg. 6, tam. 48 | Único hueco que entra: [0,64) → **base = 0** (WORST daría el mismo resultado acá, es el único). KM: `Segmento Creado 6 - Tamaño: 48` |
| 30-32 | `.../SET DI 768/MOV_OUT AX` | lógica 768 → seg.6(base 0)+0 | MMU: `768 -> 0`. CPU: `Dirección Física: 0 - Valor: 70`. Stick (16 B, base 0): `Escritura de 1 bytes` |
| 34-35 | `SET SI 128`/`MOV_IN BX` | lógica 128 → seg.1(base64)+0 → físic. 64 | CPU: `Acción: LEER - Dirección Física: 64 - Valor: 65`. Stick: `Lectura de 1 bytes` |
| 36-37 | `SET SI 256`/`MOV_IN BX` | físic. 96 | CPU: `Dirección Física: 96 - Valor: 66` |
| 38-39 | `SET SI 384`/`MOV_IN BX` | físic. 112 | CPU: `Dirección Física: 112 - Valor: 67` |
| 40-41 | `SET SI 512`/`MOV_IN BX` | físic. 144 | CPU: `Dirección Física: 144 - Valor: 68` |
| 42-43 | `SET SI 640`/`MOV_IN BX` | físic. 208 | CPU: `Dirección Física: 208 - Valor: 69` |
| 44-45 | `SET SI 768`/`MOV_IN BX` | físic. 0 | CPU: `Dirección Física: 0 - Valor: 70` |
| 46 | `EXIT` | libera seg. 1,2,3,4,5,6 | KM: 6× `Segmento Eliminado <id> - Tamaño: <t>`. Scheduler: `Pasa del estado EXEC al estado EXIT`, `finalizó su ejecución con motivo de EXIT` |

**Éste es el log que hay que mirar para la primera escritura**: `## PID: <PID> - Segmento Creado
0 - Tamaño: 64` (Kernel Memory, confirma que se creó con la base correcta *antes* de la primera
escritura) seguido de `PID: <PID> - Acción: ESCRIBIR - Dirección Física: 0 - Valor: 64` (CPU). Si
la Base del primer log no es 0, el problema está aguas arriba de la CPU (en Kernel Memory), no en
la traducción — ver Paso 2.

---

## 2. Memoria preliminar — `MEMORIA_PRE_0.prc` + hijos

Config: 1 Memory Stick de 256 bytes, `SEGMENT_MAX_SIZE=128`.

`MEMORIA_PRE_0.prc`: `INIT_PROC MEMORIA_PRE_3.prc 1` → `SLEEP 10000` → `INIT_PROC
MEMORIA_PRE_1.prc 2` → `INIT_PROC MEMORIA_PRE_2.prc 2` → `EXIT`. Scheduler: 3× `Se crea el
proceso - Estado: NEW` (uno por INIT_PROC) con prioridades 1, 2, 2.

### `MEMORIA_PRE_3.prc` (termina rápido por seg fault, según `README.md`)
| Instrucción | Detalle | Logs |
|---|---|---|
| `SET EAX 0` / `SET DI 16` | — | CPU `SET` x2 |
| `MEM_ALLOC 0 16` | crea seg. 0, tam. 16, único hueco libre → **base 0** | KM: `Segmento Creado 0 - Tamaño: 16` |
| `MOV_OUT EAX` | lógica 16 → seg.0(base0)+16. EAX es de 4 bytes: `16+4 > 16` (tam. segmento) | CPU MMU: `## MMU - SEGMENTATION FAULT: desplazamiento(16) + tamaño(4) > tamaño_segmento(16) para PID <PID>`. Kernel Scheduler: `Pasa del estado EXEC al estado EXIT`, `finalizó su ejecución con motivo de SEG_FAULT` |
| (cleanup) | — | KM: `Segmento Eliminado 0 - Tamaño: 16` (el seg fault dispara `finalizar_proceso`, que libera todo) |

### `MEMORIA_PRE_1.prc`
| Instrucción | Detalle | Logs |
|---|---|---|
| `MEM_ALLOC 0 32` | hueco único [0,256) → **base 0** | KM: `Segmento Creado 0 - Tamaño: 32` |
| `MEM_ALLOC 1 32` | hueco [32,256) → **base 32** | KM: `Segmento Creado 1 - Tamaño: 32` |
| `MEM_ALLOC 2 32` | hueco [64,256) → **base 64** | KM: `Segmento Creado 2 - Tamaño: 32` |
| `MEM_ALLOC 3 32` | hueco [96,256) → **base 96** | KM: `Segmento Creado 3 - Tamaño: 32` |
| `SET AX 10`/`SET DI 0`/`MOV_OUT AX` | lógica 0 → físic. 0 | CPU: `Dirección Física: 0 - Valor: 10` |
| `SET DI 128`/`MOV_OUT AX` | lógica 128 → seg. **1**? OJO: `num_segmento=floor(128/128)=1` pero `id` de ese segmento es 1 con base 32 → físic. 32+0=32 | CPU: `Dirección Física: 32 - Valor: 10` |
| `SET DI 256`/`MOV_OUT AX` | seg. 2 (base 64) → físic. 64 | CPU: `Dirección Física: 64 - Valor: 10` |
| `SET DI 384`/`MOV_OUT AX` | seg. 3 (base 96) → físic. 96 | CPU: `Dirección Física: 96 - Valor: 10` |
| `MEM_FREE 0` | libera seg 0 (base 0, tam 32) | KM: `Segmento Eliminado 0 - Tamaño: 32`. Huecos: [0,32) y [128,256) |
| `MEM_FREE 2` | libera seg 2 (base 64, tam 32) | KM: `Segmento Eliminado 2 - Tamaño: 32`. Huecos: [0,32), [64,96), [128,256) |
| `SLEEP 5000` | — | IO: `Haciendo sleep por 5000 milisegundos.` Scheduler: `Pasa del estado EXEC al estado BLOCK` ... `finalizó IO y pasa a READY / SUSP. READY` |
| `MEM_ALLOC 4 128` | único hueco que entra es [128,256) → **base 128** | KM: `Segmento Creado 4 - Tamaño: 128` |
| `SET DI 512`/`MOV_OUT AX` | lógica 512 → seg. 4 (base128)+0 = físic. 128 | CPU: `Dirección Física: 128 - Valor: 10` |
| `SET SI 128`/`MOV_IN BX` | seg.1(base32) → físic. 32 | CPU: `Acción: LEER - Dirección Física: 32 - Valor: 10` |
| `SET SI 384`/`MOV_IN CX` | seg.3(base96) → físic. 96 | CPU: `Dirección Física: 96 - Valor: 10` |
| `SET SI 512`/`MOV_IN DX` | seg.4(base128) → físic. 128 | CPU: `Dirección Física: 128 - Valor: 10` |
| `EXIT` | libera seg 1,3,4 | KM: 3× `Segmento Eliminado` |

### `MEMORIA_PRE_2.prc`
`MEM_ALLOC 0 64` → único hueco disponible en ese momento (depende del orden real vs.
`MEMORIA_PRE_1`, ver Paso 2). `STDIN AX BX` (8 bytes) **sí pasa por Kernel Memory**: KM debe
loguear `## PID: <PID> - Escritura - Dir. Física: <base_seg0> - Tamaño: 8` al recibir el buffer de
STDIN, y luego `STDOUT AX BX` loguea `## PID: <PID> - Lectura - Dir. Física: <base_seg0> - Tamaño:
8`. IO: `Ingrese 8 caracteres:`, luego `Inicio de IO`/`Fin de IO`, y para STDOUT `## PID: <PID> -
<contenido leído de memoria>`. `MEM_FREE 0` al final + `EXIT`.

---

## 3. Planificación preliminar — `PLANI_PRE_0.prc` + hijos

Sin memoria (`PLANIFICATION_ALGORITHM` configurable, 1 sola CPU). Todos los hijos son puro
scheduling: `Se crea el proceso - Estado: NEW`, `Pasa del estado NEW al estado READY`, `Pasa del
estado READY al estado EXEC`, ejecuciones de instrucción, y motivo de fin.

- **`PLANI_PRE_1.prc`**: 2× `SLEEP 20000` con `SET AX 1`/`SET BX 1` antes de cada uno. Si
  `SUSPENSION_TIMEOUT < 20000`, el proceso debe pasar `BLOCK → SUSPBLOCK` (log: `Pasa del estado
  BLOCK al estado SUSPBLOCK`) durante alguno de los sleeps, y al reconectar IO, `SUSPBLOCK →
  SUSPREADY` (`finalizó IO y pasa a READY / SUSP. READY` + `Pasa del estado SUSPREADY al estado
  READY`, este último solo si hay memoria libre para des-suspender, cosa trivial acá porque no usa
  memoria).
- **`PLANI_PRE_2.prc`**: bucle `SET AX 50`/`SET BX 1`/`SUB AX BX`/`JNZ AX 1` — corre 50 veces la
  resta antes de que `AX` llegue a 0 y el `JNZ` no salte. Logs: 50× (`Ejecutando: SUB - AX BX` +
  `Ejecutando: JNZ - AX 1`), controla desalojo por quantum si `RR_QUANTUM` es chico
  (`Desalojado por fin de quantum`).
- **`PLANI_PRE_3.prc`**: 4 bloques idénticos de `SET AX 1/BX 2/CX 3/DX 4/EAX 1001/EBX 1001/ECX
  1001/EDX 1001/SI 0/DI 0` + `SLEEP 100` (el último bloque sin sleep, termina en `EXIT`). Solo
  valida SET de todos los tipos de registro y sleeps cortos — 3× `Haciendo sleep por 100
  milisegundos.`
- `PLANI_PRE_0.prc` mismo: 2×`INIT_PROC PLANI_PRE_1.prc 3`, 2×`INIT_PROC PLANI_PRE_2.prc 2`,
  1×`INIT_PROC PLANI_PRE_3.prc 1`, `EXIT` — valida que con 5 procesos de prioridades 1,2,2,3,3 el
  de prioridad 1 (mayor) se ejecute primero si el algoritmo es por prioridad, o intercalado en RR.

---

## 4. `PCP.prc` + hijos (corto plazo)

Config `scheduler_corto_plazo` / `kernel_memory_corto_plazo` (sin memoria real, foco 100% en
desalojo por quantum / SJF/PCP corto plazo).

- **`PCP.prc`**: `NOOP` → 4×`INIT_PROC PCP_1.prc 3` → 2×`NOOP` → 2×`INIT_PROC PCP_2.prc 2` →
  2×`NOOP` → `INIT_PROC PCP_3.prc 1` → `EXIT`. Logs: 7× `Se crea el proceso - Estado: NEW` con
  prioridades 3,3,3,3,2,2,1 en ese orden de creación.
- **`PCP_1.prc`** (×4): 18×`NOOP` + `SET PC 0` + `EXIT`. El `SET PC 0` hace `modifico_pc=true`
  (log `Ejecutando: SET - PC 0`) y vuelve a ejecutar desde la instrucción 0 (bucle infinito real
  salvo que algo lo saque antes — revisar si el corrector espera que este script cicle varias
  veces o que se lo desaloje).
- **`PCP_2.prc`** (×2): `NOOP` → `SLEEP 5000` → 5×`NOOP` → `SLEEP 3000` → 5×`NOOP` → `SLEEP 5000` →
  5×`NOOP` → `EXIT`. 3 ciclos de IO por proceso — cada uno genera `Inicio de IO`/`Haciendo sleep
  por <N> milisegundos.`/`Fin de IO`/`finalizó IO y pasa a READY`.
- **`PCP_3.prc`**: `NOOP`→`SLEEP 10000`→2×`NOOP`→`SLEEP 1000`→2×`NOOP`→`SLEEP 1000`→2×`NOOP`→`SLEEP
  1000`→2×`NOOP`→`SLEEP 1000`→2×`NOOP`→`SET PC 0`→`EXIT`. Máxima prioridad (1) — clave para
  validar apropiación de cola más prioritaria: al crearse debería desalojar a los `PCP_1`/`PCP_2`
  en ejecución si `QUEUE_PREEMPTION=TRUE` (log: `## (<PID_desalojado>) Prioridad: <p> - Desalojado
  por cola más prioritaria por el proceso <PID_PCP_3> con prioridad 1`).

---

## 5. `PHP.prc` + hijos (herencia de prioridades)

Config `scheduler_herencia_prioridades` / `kernel_memory_herencia_prioridades`. Valida
`MUTEX_CREATE`/`MUTEX_LOCK`/`MUTEX_UNLOCK` y el cambio de prioridad por inversión.

- **`PHP.prc`**: `NOOP` → `MUTEX_CREATE MUTEX_1` → `MUTEX_CREATE MUTEX_2` → `MUTEX_CREATE MUTEX_3`
  → 2×`NOOP` → `INIT_PROC PHP_1.prc 5` → `INIT_PROC PHP_2.prc 4` → `SLEEP 10000` → 5×`INIT_PROC
  PHP_3.prc 3` → `NOOP` → `INIT_PROC PHP_4.prc 2` → 2×`NOOP` → `INIT_PROC PHP_5.prc 1` → `EXIT`.
  Logs: 3× `## Mutex MUTEX_1/2/3 creado`; luego `Se crea el proceso` con prioridades 5,4,3,3,3,3,3,
  2,1 en ese orden.
- **`PHP_1.prc`** (prio 5, más baja): `MUTEX_LOCK MUTEX_1` (toma el mutex de entrada — log `Toma el
  Mutex MUTEX_1`), bucle `SET AX 20`/`SET BX 1` + `SLEEP 1000` + `SUB AX BX`/`JNZ AX 3` (20
  iteraciones, 20× sleep de 1000ms), `MUTEX_UNLOCK MUTEX_1` (`Libera el Mutex MUTEX_1`), `EXIT`.
- **`PHP_2.prc`** (prio 4): `SLEEP 10000` primero, luego `MUTEX_LOCK MUTEX_2` (toma libre → `Toma
  el Mutex MUTEX_2`), mismo patrón de 20 iteraciones con sleep 1000, `MUTEX_UNLOCK MUTEX_2`.
- **`PHP_3.prc`** (×5, prio 3): `SLEEP 15000`, luego `SET AX 10`/`SET BX 1`, `MUTEX_LOCK MUTEX_3`
  — el primero que llega loguea `Toma el Mutex MUTEX_3`, los siguientes 4 quedan bloqueados
  (`Pasa del estado EXEC al estado BLOCK`); si su prioridad (3) es más alta que la del dueño actual
  del mutex, corresponde `## <PID_dueño> Cambio de prioridad: <p_dueño> - 3` (herencia). Bucle
  `SLEEP 1000` + `MUTEX_UNLOCK MUTEX_3` + `JNZ AX 3` — repite 10 veces liberando y re-tomando el
  mismo mutex. Cada `MUTEX_UNLOCK` debe loguear `## <PID> Cambio de prioridad: 3 - <prioridad
  original>` si hubo herencia previa, y despertar al siguiente en cola (`Toma el Mutex MUTEX_3` +
  `Pasa del estado BLOCK al estado READY`).
- **`PHP_4.prc`** (prio 2): `SLEEP 20000`, `MUTEX_LOCK MUTEX_1` (bloquea si `PHP_1` sigue con el
  mutex tomado, dispara herencia sobre `PHP_1`: `## <PID_PHP_1> Cambio de prioridad: 5 - 2`),
  `NOOP`, `MUTEX_UNLOCK MUTEX_1` (`## <PID_PHP_1_o_PHP_4> Cambio de prioridad: 2 - 5` al devolver
  la prioridad original), `EXIT`.
- **`PHP_5.prc`** (prio 1, la más alta): `SLEEP 30000`, `MUTEX_LOCK MUTEX_2` (similar herencia
  sobre quien tenga `MUTEX_2`, que es `PHP_2` con prioridad 4 → `Cambio de prioridad: 4 - 1`),
  `NOOP`, `MUTEX_UNLOCK MUTEX_2`, `EXIT`.

---

## 6. `PMP.prc` + hijos (mediano plazo)

Config `scheduler_mediano_plazo` / `kernel_memory_mediano_plazo` (4 sticks 16+16+32+64=128 bytes,
`SEGMENT_MAX_SIZE=128`, `SUSPENSION_TIMEOUT=10000`, algoritmo `CMN` con colas `[FIFO,FIFO,FIFO,
FIFO]`). Foco: suspender por IO larga y volver a traer a memoria.

- **`PMP.prc`**: `NOOP` → `INIT_PROC PMP_1.prc 2` → `SLEEP 5000` → `INIT_PROC PMP_2.prc 1` →
  `SLEEP 5000` → `INIT_PROC PMP_3.prc 1` → `SLEEP 5000` → `INIT_PROC PMP_4.prc 1` → `EXIT`.
- **`PMP_1.prc`** (prio 2): `MEM_ALLOC 0 64` (hueco único al arrancar → **base 0** si nada más
  ocupó memoria antes). `STDIN` de a 16 bytes en direcciones lógicas 0,16,32,48 (todas dentro del
  segmento 0, tam. 64: KM logs `Escritura - Dir. Física: <base+0/16/32/48> - Tamaño: 16` por cada
  una — recordar que STDIN sí pasa por KM). `SLEEP 60000` → con `SUSPENSION_TIMEOUT=10000` el
  proceso se **suspende a los 10s** (`Pasa del estado BLOCK al estado SUSPBLOCK`, y en Kernel
  Memory el segmento pasa a SWAP: log de SWAP `## Escritura del bloque: <N>` × ceil(64/block_size),
  no hay log de "Segmento Eliminado" — el segmento se mueve, no se libera). Luego `STDOUT` de las
  mismas 4 direcciones (dispara des-suspensión antes: `Pasa del estado SUSPREADY al estado READY`,
  SWAP `## Lectura del bloque: <N>` × N, KM `Lectura - Dir. Física: <nueva_base+offset> - Tamaño:
  16` ×4 — **la base puede haber cambiado** tras la des-suspensión, según el hueco que haya en ese
  momento).
- **`PMP_2.prc`** y **`PMP_3.prc`** (prio 1, scripts idénticos): `MEM_ALLOC 0 32`, `STDIN` en 0 y
  16 (16 bytes c/u), `SLEEP 30000` (suspende también, `SUSPENSION_TIMEOUT=10000`), `STDOUT` en 0 y
  16, `SLEEP 8000` (no llega a 10000 → no vuelve a suspender), `EXIT`.
- **`PMP_4.prc`** (prio 1): 4×`MEM_ALLOC <id> 32` (segmentos 0,1,2,3 de 32 c/u → 128 bytes, llena
  toda la memoria del sistema), `SLEEP 8000`, luego libera de a uno con `SLEEP 2000` entre medio:
  `MEM_FREE 0`,`1`,`2`,`3` — cada `MEM_FREE` debe loguear `Segmento Eliminado <id> - Tamaño: 32` y,
  si había algún proceso pendiente de memoria (p.ej. otro `PMP_x` esperando des-suspenderse),
  disparar `## (<PID>) finalizó espera de memoria y pasa a READY` o similar tras la notificación
  `MEM_NUEVA_MEMORIA`.
- **`PMP_v2.prc`** (variante en la raíz de `scripts/`): mismo patrón que `PMP.prc` pero con
  `SLEEP 8000` en vez de `5000` entre cada `INIT_PROC` — usar si el timing de `5000` no alcanza
  para separar bien los eventos en el log.

---

## 7. Scripts de integración (`ES3_*.prc`, `proceso0.txt`)

Estos **no son tests unitarios**: orquestan varios de los anteriores como **hermanos**
(`INIT_PROC` sin esperar a que el anterior termine), en la misma corrida de Kernel Scheduler /
Kernel Memory. Sirven para stress-test de concurrencia, pero **invalidan cualquier supuesto de
"memoria recién arrancada"** para los hijos que usan memoria (ver Paso 2 — esto es exactamente lo
que le pasa a `PLANI_MEM.prc` cuando se lo corre así).

- **`proceso0.txt`**: `INIT_PROC PCP.prc / PHP.prc / PMP.prc / PLANI_MEM.prc / MEMORIA_PRE_0.prc /
  PLANI_PRE_0.prc` (los 6, todos prioridad 1) → `EXIT`. Corre las 6 familias de test en paralelo.
- **`ES3_1.prc`**: igual que `proceso0.txt` pero **dos veces seguidas** (12 `INIT_PROC` + `EXIT`).
- **`ES3_2.prc`**: 6×`PCP.prc`, `NOOP`, 6×`PMP.prc`, `NOOP`, 6×`PHP.prc`, `NOOP`, 6×`PLANI_MEM.prc`,
  `NOOP`, `EXIT` — stress de una sola familia a la vez pero con 6 instancias concurrentes; para
  `PLANI_MEM.prc` en particular, 6 instancias simultáneas **compiten por el mismo pool físico**
  (240 bytes) y muy probablemente varias queden con `ALLOC_PENDIENTE`/compactación.
  Ver Paso 2 sobre por qué esto ya alcanza para que la "primera escritura" de una instancia
  cualquiera de `PLANI_MEM` no empiece en dirección física 0.
- **`ES3_3.prc`**: `2×PCP.prc`, `2×PHP.prc`, `2×PLANI_MEM.prc`, `SLEEP 2000`, `SET PC 0`, `EXIT` —
  además hace `SET PC 0` al final, así que **todo el bloque se repite en loop infinito** (más
  hermanos de `PLANI_MEM.prc` compitiendo por memoria en cada vuelta).
- **`ES3_4.prc`**: `SET AX 5`/`SET BX 3`/`SUM AX BX`/`SLEEP 2000`/`EXIT` — este es un script
  suelto, mínimo, no relacionado a los anteriores (probablemente un smoke test de SUM). Log: `SUM -
  AX BX`, con `AX` pasando de 5 a 8 (ambos de 1 byte, sin overflow).

> Nota: había dos archivos distintos llamados igual en la carpeta — el contenido real de
> `ES3_3.prc`/`ES3_4.prc` en el repo actual es el que se describe arriba (confirmado leyendo el
> archivo); si a mano tenían anotado otro contenido para estos nombres, convendría re-chequear cuál
> se corrió realmente en la corrección.
