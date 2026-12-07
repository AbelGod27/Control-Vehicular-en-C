# Revisión y reorganización - Control Vehicular v2

Fecha: 7 de diciembre de 2026

**Resultado:** el código compila sin advertencias con `make` (`-Wall -Wextra -Wpedantic -Werror`),
también con `clang` y con el analizador `gcc -fanalyzer`. La prueba automática del servidor
(`pruebas/prueba_servidor.c`, 26 casos) pasa completa. El cliente se probó en una terminal real:
iniciar sesión, registrar vehículo con errores y corrección, listas, crear cuenta, Ctrl+C y servidor caído.

La versión original **también compilaba sin errores**; los problemas encontrados son de lógica,
de comunicación entre procesos y de uso.

---

## 1. Cómo quedó ordenado

Cada archivo `.c` ahora empieza igual:

1. Un comentario que explica **qué hace el archivo** y una lista de sus secciones.
2. Los `#include`.
3. Constantes y variables globales, cada una con un comentario corto.
4. **Prototipos de TODAS las funciones**, agrupados por tema.
5. `main` (en servidor.c y cliente.c), para leer el programa de arriba hacia abajo.
6. Las funciones, en el mismo orden que los prototipos, separadas por bloques
   `/* ===== 7. Propietarios ===== */`.

| Archivo | Qué contiene |
|---|---|
| `comun.h / comun.c` | Estructuras, catálogos y **todas las validaciones** (las usan cliente y servidor, así revisan con las mismas reglas). |
| `memoria.h / memoria.c` | Memoria compartida y semáforos. `memoria.h` explica paso a paso cómo se comunican cliente y servidor. Dividido en lado SERVIDOR y lado CLIENTE. |
| `archivos.h / archivos.c` | Lectura y escritura de los `.dat`. Ahora usa 3 funciones genéricas (`leer_registros`, `agregar_registro`, `escribir_archivo_completo`) en lugar de repetir el mismo código 4 veces. Los movimientos se movieron aquí desde servidor.c. |
| `servidor.c` | 12 secciones: main, hilos, permisos, sesión, propietarios, vehículos, entradas/salidas, cuentas, contraseñas, utilidades. |
| `cliente.c` | 12 secciones: main, menús, sesión, propietarios, vehículos, control de acceso, mi perfil, cuentas, comunicación, interfaz. |

### Funciones que se simplificaron

- **Cliente:** el bloque repetido ~25 veces (`sem_wait(turno)` → operación → `enviar_peticion()` →
  copiar mensaje → `sem_post(turno)`) ahora es una sola función: `solicitar(operacion, mensaje)`.
- **Cliente:** `leer_texto` y `leer_contrasena` comparten un solo editor (`editar_linea`).
- **Cliente:** pedir contraseña + confirmación está en `pedir_contrasena_nueva()` (antes se repetía 3 veces).
- **Cliente:** las 4 tablas usan `mostrar_lista()` (con desplazamiento) y `agregar_celda()`.
- **Servidor:** los permisos están en un solo lugar: `motivo_para_negar(operacion)`.
- **Servidor:** la sesión de cada hilo es una estructura `Sesion` (antes eran 3 variables sueltas).
- **Servidor:** se quitaron los `memset(clave...)` repetidos en cada salida; ahora cada operación con
  contraseña tiene una función "envoltura" que la borra una sola vez al final.

### Nombres que cambiaron

| Antes | Ahora |
|---|---|
| `crear_memoria` / `borrar_memoria` | `servidor_crear_ipc` / `servidor_destruir_ipc` |
| `avisar_cierre_servidor` | `servidor_avisar_cierre` |
| `esperar_nueva_conexion` / `tomar_cliente_pendiente` / `liberar_cliente` | `servidor_esperar_conexion` / `servidor_tomar_cliente` / `servidor_liberar_cliente` |
| `abrir_memoria` / `cerrar_memoria` | `cliente_conectar` / `cliente_desconectar` |
| `servidor_disponible` / `esperar_respuesta_cliente` | `cliente_servidor_activo` / `cliente_esperar_respuesta` |
| `turno`, `peticion`, `respuesta` | `sem_turno`, `sem_peticion`, `sem_respuesta` |
| `ConexionClienteServidor` | `ConexionCliente` |
| `atender` / `servir_cliente` | `ejecutar_operacion` / `atender_cliente` |
| `pid_activo` y `proceso_activo` (duplicadas) | `proceso_activo` (una sola, en memoria.c) |
| `esperar_semaforo` y `esperar_peticion_cliente` (duplicadas) | `esperar_semaforo` (una sola) |
| `leer_movimientos_local` (servidor.c) | `leer_movimientos` / `guardar_movimiento` (archivos.c) |
| `mayusculas` | `convertir_mayusculas` (comun.c) |
| `inicializar_usuarios` | `crear_admin_si_no_hay_usuarios` |
| Números mágicos `1`, `2`, `27`... | `MOVIMIENTO_ENTRADA`, `SLOT_PENDIENTE`, `TECLA_ESC`, `TAM_MENSAJE`... |

El protocolo (números de operación y estructura `Memoria`) **no cambió**: los `.dat` existentes siguen sirviendo.

---

## 2. Errores encontrados, de más grave a menos grave

### Graves

1. **La contraseña de admin del README no funcionaba.** El README decía `Admin-Emilio123!`, pero el
   servidor creaba la cuenta con `AdminCV2026!`, y el README no decía que el usuario es `admin`.
   → *Corregido:* una constante `CLAVE_ADMIN_INICIAL` en servidor.c y README actualizado.
   Ojo: si ya existe `usuarios.dat`, la contraseña vieja sigue guardada ahí.
2. **Respuestas desordenadas después de un tiempo de espera (IPC).** Si el servidor tardaba más de 15 s,
   el cliente marcaba "conexión perdida", pero los submenús Propietarios, Vehículos, Administración y
   Control de acceso no lo revisaban y dejaban seguir enviando pedidos. Si la respuesta atrasada llegaba
   después, se emparejaba con el pedido siguiente (datos de una operación mostrados en otra).
   → *Corregido:* `solicitar()` ya no envía nada sin conexión y `menu()` regresa hasta salir.
3. **Las listas se cortaban sin aviso.** Solo se mostraban las filas que cabían en la pantalla (~18);
   con más propietarios o vehículos el resto era invisible.
   → *Corregido:* listas con desplazamiento (flechas, RePág/AvPág) y "Mostrando 1-18 de 45".
4. **El servidor confiaba en que los textos de la memoria compartida terminan en `'\0'`.**
   En alta/modificación de propietario y vehículo, búsqueda y entradas/salidas se usaba `strlen`
   y `mayusculas` sobre esos textos. Un cliente con un texto sin terminar hacía leer y **escribir**
   fuera del arreglo en el servidor.
   → *Corregido:* `terminar_textos_propietario/vehiculo()` antes de usar cualquier dato recibido.

### Medios

5. **`menu()` solo detectaba que el servidor se cayó después de presionar una tecla.**
   → *Corregido:* revisa cada medio segundo y avisa solo.
6. **ESC en el panel principal cerraba la sesión, y en "Bienvenido" cerraba el programa, sin preguntar.**
   Como ESC significa "regresar" en todas partes, era fácil salirse por accidente.
   → *Corregido:* pide confirmación.
7. **Al modificar un propietario o vehículo, el tipo se reiniciaba a la primera opción**
   (ALUMNO / AUTOMÓVIL). Dar ENTER cambiaba el tipo sin querer.
   → *Corregido:* empieza marcado en el tipo actual.
8. **`alta_vehiculo`, `modificar_vehiculo` y `modificar_propietario` revisaban el id comparándolo con la
   CANTIDAD de registros** (`id > n`) en lugar de buscarlo. Hoy funciona porque nunca se borra nada,
   pero falla en cuanto haya huecos. → *Corregido:* se busca por id y los ids nuevos son "mayor + 1".
9. **Se podían tener cuentas "Admin" y "admin" a la vez:** crear cuenta ignoraba mayúsculas, pero
   renombrar no. → *Corregido.*
10. **Si el servidor no podía leer un archivo, la lista decía "No hay registros".** El error se ocultaba.
    → *Corregido:* se muestra el mensaje del servidor.
11. **Ctrl+C en el cliente llamaba `exit()` dentro del manejador de señal** (no es seguro; lo marca
    `gcc -fanalyzer`) y no avisaba al servidor. → *Corregido:* solo pone una bandera y el programa sale limpio.
12. **Los errores de validación no decían qué campo estaba mal** ("Revisa placa, marca y año").
    → *Corregido:* `error_en_propietario()` y `error_en_vehiculo()` dicen el campo y el formato correcto.

### Menores

13. ESC tardaba 1 segundo en responder (retraso por defecto de ncurses). → `set_escdelay(25)`.
14. Las tablas se desacomodaban con acentos o ñ ("AUTOMÓVIL", "Muñoz") y la de vehículos medía
    más de 80 columnas. → columnas medidas en caracteres reales y recortadas al ancho de la terminal.
15. Se aceptaba la placa `-----`. → debe tener al menos una letra o número.
16. Entradas/salidas: el mensaje decía "máximo 15 caracteres" (son 10) y una placa de solo números
    (`12345`) se tomaba como ID. → números de menos de 5 dígitos son ID; lo demás, placa.
17. Con 16 clientes conectados, el cliente decía "Primero ejecuta ./servidor". → mensaje correcto.
18. La bitácora repetía líneas y no decía qué usuario hizo cada operación. → una línea por operación con usuario.
19. "Modificar cuenta" pedía el "ID numérico del propietario" mientras el resto del sistema usa la
    boleta / No. de empleado / INE. → ahora pide la boleta.
20. En "Mi perfil" del admin aparecía "ID de propietario asociado: 0". → se oculta.
21. Código duplicado en cliente y servidor (requisitos de contraseña, nombre de usuario, espera de
    semáforo, revisión de PID). → una sola versión en comun.c / memoria.c.

### Recomendaciones que NO apliqué (cambian el diseño; tú decides)

- ~~Cualquiera que conozca la boleta de un propietario puede crear una cuenta ligada a él.~~
  → *Resuelto después* con la activación por token (ver sección 5).
- **El historial de entradas/salidas se llena en 200 movimientos en total** (`MAX_REGISTROS`).
  En un estacionamiento real eso son pocos días. Sugerencia: un límite propio más grande
  (`MAX_MOVIMIENTOS`) o guardar solo los más recientes.
- No hay forma de **eliminar** propietarios ni vehículos.
- Un usuario normal no puede registrar sus propios vehículos (solo el admin).

---

## 3. ¿Es entendible para el usuario?

**Sí, en general.** Está todo en español, los menús son cortos, hay colores para éxito y error,
se puede usar con flechas o con números y los formularios conservan lo escrito cuando hay un error.

Lo que confundía y ya se mejoró:

| Problema | Ahora |
|---|---|
| ESC sacaba de la sesión o del programa sin aviso | Pregunta "¿Cerrar sesión?" / "¿Salir del programa?" |
| Error genérico "Revisa los datos" | Dice el campo y cómo debe ir: "Teléfono: deben ser 10 dígitos, o déjalo vacío." |
| No se sabía que ENTER en el último campo guarda | La ayuda inferior lo dice: "ENTER: siguiente (en el último: GUARDAR)" |
| Listas largas cortadas | Desplazamiento y contador "Mostrando 1-18 de 45" |
| "Crear cuenta" no explicaba que el propietario debe existir | Pasos 1/2/3 con explicación en cada uno |
| No se veía quién tenía la sesión | La barra superior muestra "Sesión: usuario" |
| Registrar entradas una por una obligaba a volver al menú | Tras registrar, ENTER deja capturar el siguiente vehículo |
| Tablas desalineadas con acentos | Columnas alineadas |
| Al caerse el servidor, el cliente no avisaba hasta presionar algo | Avisa solo y se cierra limpio |

Sugerencias pendientes para la interfaz:

- Para modificar un propietario o vehículo hay que saber su **ID**; sería más cómodo elegirlo de la
  lista o buscarlo por boleta/placa.
- Una pantalla de "Ayuda" con las teclas (por ahora están en la línea inferior de cada pantalla).

---

## 4. Cómo verificar

```
make            # debe terminar sin mensajes de error ni advertencias
make prueba     # compila la prueba automática
```

Para la prueba, en una carpeta vacía: terminal 1 `ruta/servidor`, terminal 2
`ruta/pruebas/prueba_servidor`. Debe terminar con `FALLOS: 0`.

---

## 5. Activación de cuentas con token (agregado después)

Antes, cualquiera que supiera la boleta de otra persona podía crear una cuenta a su nombre
y ver sus datos y vehículos. Ahora:

1. La persona crea su cuenta sin sesión → queda **pendiente** y el cliente le muestra un
   **token** de 8 caracteres (ejemplo `K7QM-4XPA`, sin 0/O ni 1/I/L para no confundirlos).
2. Lleva el token y su credencial al administrador.
3. El admin entra a *Gestión de cuentas → Validar cuenta con token*, escribe el token (con o sin
   guion, mayúsculas o minúsculas) y ve la cuenta y el propietario. Si la credencial coincide,
   la **activa**; si no, la **rechaza** y se elimina.
4. Mientras está pendiente, la cuenta no puede iniciar sesión. Si la persona pierde el token,
   al intentar entrar con su contraseña correcta se le muestra otra vez.

Detalles:

- Las cuentas que crea el admin quedan activas de una vez.
- *Ver cuentas* tiene una columna ESTADO (Activa / Pendiente). Los tokens nunca se envían en
  la lista: solo los conoce la persona.
- `Usuario` tiene dos campos nuevos (`estado`, `token`). Un `usuarios.dat` anterior se
  convierte solo al iniciar el servidor y todas sus cuentas quedan **activas**.
- Operaciones nuevas (solo admin): `CONSULTAR_TOKEN` (20) y `VALIDAR_CUENTA` (21).
- Como cambió la estructura `Memoria`, los nombres de IPC pasaron de `_v2` a `_v3`: un cliente
  de la versión anterior no se puede conectar a este servidor por error.
- La prueba automática tiene 15 casos nuevos para este flujo (41 en total).
