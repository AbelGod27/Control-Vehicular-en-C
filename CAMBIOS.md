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

---

## 6. Formato de boleta

- **ALUMNO, DOCENTE y EGRESADO** deben capturar una boleta / No. de empleado de **exactamente
  10 dígitos que empiece con `20`**. Los primeros 4 dígitos son el año de ingreso y **no pueden
  ser un año futuro** (`2099...` se rechaza). Ejemplo: `2023630145`. Si no, el formulario dice:
  *"Boleta / No. de empleado: 10 dígitos; los 4 primeros son el año de ingreso (ej. 2023630145)."*
- PAAE, DIRECTIVO, VISITANTE y PROVEEDOR siguen igual: 3 o más letras o números.
- La regla está en `comun.c` (`tipo_usa_boleta`, `boleta_valida`), así cliente y servidor revisan igual.
- Los propietarios ya guardados con otro formato no se borran ni se cambian solos, pero para
  modificarlos hay que corregirles la boleta.
- La prueba automática tiene 4 casos nuevos para esto.

---

## 7. Iniciar sesión con la boleta y una cuenta por propietario

- **Se inicia sesión con la boleta** / No. de empleado / INE, sin importar mayúsculas. El
  nombre de usuario desapareció para los usuarios: su cuenta se llama igual que su boleta.
  Los administradores siguen entrando con su nombre (por ejemplo `admin`).
- **Cada propietario tiene una sola cuenta** (activa o pendiente). Crear cuenta ya avisa en el
  paso 1 si esa boleta ya tiene una: *"Si no la creaste tú, acude al administrador."*
- Crear cuenta ahora tiene 2 pasos: boleta y contraseña.
- En *Mi perfil*, un usuario solo puede cambiar su contraseña. El admin puede cambiar también
  su nombre.
- *Modificar cuenta* (admin): para una cuenta de usuario se elige el propietario por boleta y
  la cuenta toma esa boleta como nombre; no deja ligarla a un propietario que ya tiene otra.
- Si el admin corrige la boleta de un propietario, su cuenta se renombra sola y desde ese
  momento entra con la boleta nueva.
- **Datos existentes:** al iniciar, el servidor ajusta `usuarios.dat` y avisa en la terminal:
  si un propietario tiene varias cuentas conserva la primera activa (o la primera pendiente si
  no hay activas) y elimina las demás; las cuentas de usuario pasan a llamarse como su boleta.
- El token de activación sigue siendo aleatorio: la boleta no sirve como token porque no es
  secreta (cualquiera que la conozca podría hacerse pasar por su dueño).
- La prueba automática tiene 54 casos en total.

---

## 8. El usuario escribe sus datos y el administrador los valida

- **Crear cuenta** (en "Bienvenido") ya no necesita que el admin registre antes al propietario.
  Tiene 3 pasos:
  1. Tipo y boleta. Se revisa el formato y que nadie haya registrado esa boleta.
  2. Datos personales: nombre, apellidos, teléfono, correo y escuela.
  3. Contraseña.
- El servidor guarda los datos y una cuenta **pendiente** con su token. Mientras esté pendiente,
  no se le pueden registrar vehículos.
- En *Gestión de cuentas → Validar cuenta con token*, el admin ve **todos** los datos que
  escribió la persona y los compara con su credencial:
  - *Validar datos y activar la cuenta*: queda activa y ya puede iniciar sesión.
  - *Rechazar*: se borran la cuenta y los datos que escribió (si no tienen vehículos).
- Si alguien intenta registrar una boleta que ya existe, se le pide acudir al administrador.
- *Gestión de cuentas → Crear cuenta* (admin) sigue sirviendo para los propietarios que el
  admin registró él mismo: pide boleta y contraseña, y la cuenta queda activa de una vez.
- Si el admin necesita corregir algún dato después de validar, usa *Propietarios → Modificar*.
- La prueba automática tenía 65 casos en ese momento.

---

## 9. Datos en archivos de texto y contraseña `admin`

- Los datos ahora se guardan en **archivos de texto**: `propietarios.txt`, `vehiculos.txt`,
  `usuarios.txt` y `movimientos.txt`. Antes eran `.dat` binarios.
  - Una línea por registro y los campos separados por `|`.
  - La primera línea (`# id|tipo|...`) dice qué es cada columna.
  - Si un texto trae `|`, `\` o un salto de línea, se guarda como `\|`, `\\` o `\n`.
  - Si una línea está dañada (faltan campos, un número no es número, un texto es demasiado
    largo), el servidor no lee el archivo y avisa, igual que antes con los `.dat`.
  - Se siguen reescribiendo con un archivo temporal + `rename`, así un error no borra datos.
- **Conversión automática:** si al iniciar existen los `.dat` y todavía no los `.txt`, el
  servidor los convierte (incluye los formatos viejos de `usuarios.dat`) y borra cada `.dat`
  ya convertido. Si la conversión falla, el servidor no arranca y ese `.dat` queda intacto.
- **Contraseña del administrador:** ahora es `admin`. Se usa al crear la cuenta por primera
  vez, y también al convertir un `usuarios.dat` existente: la cuenta `admin` pasa a tener esa
  contraseña una sola vez, y las demás cuentas conservan la suya. Como `admin` no cumple los
  requisitos de contraseña, conviene cambiarla en *Mi perfil*.
- `.gitignore` ignora los `.txt` de datos y los `.tmp`.

---

## 10. Solo el usuario se registra

Como cada persona registra sus datos al crear su cuenta, el administrador ya no registra:

- Se quitó *Propietarios → Registrar propietario*. Quedan *Ver* y *Modificar*.
- Se quitó *Gestión de cuentas → Crear cuenta*. Quedan *Validar cuenta con token*, *Ver*,
  *Modificar* y *Eliminar*.
- En el servidor se quitó la operación `ALTA_PROPIETARIO`. `CREAR_USUARIO` solo se acepta sin
  sesión; si la pide el admin, responde: *"Cada persona crea su cuenta desde "Crear cuenta",
  sin iniciar sesión"*.
- El admin sigue registrando vehículos y entradas/salidas, pero solo para propietarios ya
  validados.
- La prueba automática se reescribió: todos los propietarios entran por registro propio y
  validación con token. Tiene 58 casos.

---

## 11. Reclamar un registro, eliminar propietarios y cierre de sesión forzado

- **Reclamar un registro sin cuenta:** si la boleta ya está registrada (por ejemplo, la registró
  el admin en una versión anterior) y no tiene cuenta, *Crear cuenta* solo pide la contraseña.
  La cuenta queda pendiente y ligada a esos datos (no se guardan datos nuevos). El admin la
  valida con el token como cualquier otra.
- **Rechazar una solicitud** ahora tiene dos formas:
  - *Borrar la cuenta y también los datos*: para solicitudes falsas o equivocadas.
  - *Borrar solo la cuenta*: los datos se quedan y la persona correcta puede reclamarlos.
- **Eliminar propietario** (*Propietarios → Eliminar*, operación `ELIMINAR_PROPIETARIO`): borra
  al propietario, su cuenta y sus vehículos. El historial de entradas y salidas se conserva.
- **Cierre de sesión forzado:** si el admin elimina o cambia una cuenta (la borra, le cambia el
  rol, el propietario o la boleta) mientras esa persona está conectada, el servidor le avisa a
  su cliente. El cliente muestra *"El administrador eliminó o cambió tu cuenta. Se cerró tu
  sesión."* y regresa a "Bienvenido".
  - El servidor guarda la sesión de cada cliente conectado en `sesiones_abiertas` (con su
    propio mutex) y, después de cada cambio que hace un admin, revisa cuáles ya no son válidas.
  - El aviso viaja en el campo nuevo `Memoria.sesion_cerrada`; el cliente lo revisa mientras
    espera teclas, cada medio segundo.
  - Como cambió la estructura `Memoria`, los nombres de IPC pasaron a `_v4`: hay que compilar
    servidor y cliente juntos.
- La prueba automática tiene 71 casos. Uno abre un segundo cliente con `fork` para comprobar
  que su sesión se cierra cuando el admin elimina su cuenta.

---

## 12. Mensajes de error que dicen exactamente qué está mal

Antes, cada formulario mostraba solo el **primer** error, con un mensaje general
(por ejemplo *"Correo: formato no válido"*). Ahora muestra **todos** los errores juntos y,
en cada uno, **qué** está mal:

```
Corrige estos 3 datos:
- Nombre: tiene "0"; usa solo letras, espacios, guion o apóstrofo.
- Teléfono: tiene "-"; solo lleva números (o déjalo vacío).
- Correo: le falta la @ (ej. nombre@ipn.mx, o déjalo vacío).
```

- **Datos de propietario y vehículo:** dice el carácter que no se permite, cuántos dígitos
  tiene la boleta o el teléfono y cuántos deben ser, o qué le falta al correo (la @, el
  nombre antes de la @, el punto del dominio...).
- **Boleta:** distingue si tiene letras, si le faltan o sobran dígitos, si no empieza con 20 o
  si el año todavía no llega.
- **Contraseña:** dice cuántos caracteres tiene y qué le falta (mayúscula, minúscula, número o
  símbolo), todo en una línea.
- **Nombre de usuario y token:** dicen qué carácter sobra o cuántos caracteres faltan. En el
  token se avisa que no se usan 0, O, 1, I ni L.
- **IDs, año, placa:** repiten lo que se escribió, por ejemplo *"ID: "abc" no es un ID
  válido"*, o *"No existe un propietario con el ID 7"*.
- Cliente y servidor usan las mismas funciones (`comun.c`): `error_en_propietario`,
  `error_en_vehiculo`, `error_en_boleta`, `error_en_contrasena`, `error_en_nombre_usuario`
  y `error_en_token`.
- El cliente muestra los mensajes de varias líneas completos y los parte si no caben en el
  ancho de la terminal. En la bitácora del servidor se guardan en una sola línea.
- `TAM_MENSAJE` pasó de 200 a 1024 para que quepan varios errores. Como cambió `Memoria`,
  los nombres de IPC pasaron a `_v5`.
- Se quitó otro `for` sin condición en `etiquetas_dominio_validas` (comun.c).
- La prueba automática tiene 72 casos. Uno revisa que, con 3 datos mal, se listen los 3 con
  su motivo.

---

## 13. Interfaz: tablas que se ajustan y pantallas nuevas

- **Tablas al ancho de la terminal:** todas las listas usan `mostrar_tabla` (cliente.c).
  - Cada columna mide lo que su texto más largo. Si no cabe todo, se recortan primero las
    columnas más anchas, sin bajar de un mínimo.
  - En una terminal ancha se ve todo completo; en una de 80 columnas ya no se sale nada por la
    derecha.
  - En *Mis vehículos* el usuario ya no ve la columna DUEÑO, porque siempre es él.
  - *Ver propietarios* ahora también muestra el correo.
- **Vehículos dentro ahora** (*Control de acceso*): lista los vehículos cuyo último movimiento
  fue una entrada, con tipo, marca, color, dueño y hora de entrada, ordenados por hora.
- **Historial más completo:** muestra el tipo y el dueño de cada vehículo. Antes de mostrarlo
  pide una placa (o parte de ella) para filtrar; vacío muestra todo.
- **Ver cuentas** muestra el nombre del propietario en lugar de su número de ID.
- **Entrada o salida rechazada** dice por qué y desde cuándo:
  - *"El vehículo MT-77A ya está dentro: entró el 2026-12-07 14:22:03 y no tiene salida
    registrada."*
  - *"... no está dentro: su última salida fue el ..."*
  - *"... nunca ha registrado una entrada."*
- **Servidor:** `LISTA_MOVIMIENTOS` y `LISTA_USUARIOS` también mandan "datos de apoyo"
  (propietarios y vehículos) para mostrar nombres. Esos datos van seguidos y terminan en el
  primer registro con `id` 0.
  - Antes el cliente buscaba al dueño en la posición `id - 1`, y eso fallaba con ID mayores a
    200 (puede pasar al borrar y volver a registrar).
- La prueba automática tiene 74 casos.
- **Pie de pantalla que no se corta:** las instrucciones de abajo usan `pie()`, que pone el
  texto completo si cabe y, si no, una versión corta. Por ejemplo, en una terminal de 80
  columnas los formularios dicen *"TAB: otro campo   ENTER: siguiente / GUARDAR   ESC:
  cancelar"*.
- **Sin nombre repetido:** el panel dice *"Panel de ADMINISTRADOR"*; el nombre de la sesión
  sale solo en la barra de arriba.
- **Confirmar con contexto:** las preguntas Sí/No aparecen abajo, debajo de una línea, sin
  borrar lo que hay en pantalla. *Eliminar propietario* ya no pide una tecla antes de
  confirmar: la pregunta sale debajo de sus datos.
- **Ver cuentas** muestra el ID del propietario (columna *ID PROP.*) además de su nombre.
- Se partieron en dos renglones dos textos que no cabían en 80 columnas.


---

## 14. Prueba con varios clientes a la vez

Se probó con 3 clientes reales abiertos al mismo tiempo (dos `admin` y un usuario):

- **Choque de movimientos:** los dos administradores registraron la entrada o salida del
  mismo vehículo en el mismo instante, 10 veces seguidas. En cada vuelta solo uno lo logró y
  el otro recibió el motivo (*"ya está dentro: entró el …"*). El archivo quedó con 10 líneas
  que alternan entrada y salida, sin duplicados.
- **Cuenta eliminada con sesión abierta:** el usuario regresa a la bienvenida con el aviso.
- **Cliente cerrado de golpe** (`kill -9`): el servidor lo detecta en unos 2 segundos, borra
  su memoria y sus semáforos, y otro cliente puede entrar.
- **Ctrl+C al servidor con clientes conectados:** los desconecta, escribe "Servidor
  terminado.", no deja nada en `/dev/shm` y los clientes avisan que se perdió la conexión.

Arreglos que salieron de la prueba:

- El aviso *"Se cerró tu sesión"* decía en el pie *"ENTER: corregir / intentar de nuevo"*;
  ahora dice *"Presiona ENTER para continuar"* (`mostrar_aviso`).
- Si el servidor se caía mientras se veía una tabla, el cliente no avisaba hasta presionar
  una tecla, y luego salía sin mostrar el aviso. Ahora la tabla vigila al servidor y, si
  ninguna pantalla mostró *"Se perdió la conexión"*, se muestra antes de salir.
- La bitácora registraba los cierres de sesión como `usuario=-`; ahora dice quién la cerró.

---

## 15. Cambio de tamaño de la ventana y tamaño mínimo

- **Tamaño mínimo 80 x 24:** si la terminal es más chica (al abrir el cliente o al achicarla
  después), solo se muestra *"La ventana es muy pequeña. Agrándala a por lo menos 80 x 24
  (ahora: 70 x 20)"* hasta que la agranden. Mientras tanto se sigue revisando si el servidor
  sigue vivo y si la sesión se cerró, para avisar al regresar.
- **Redibujar al cambiar el tamaño (`KEY_RESIZE`):** se atiende en un solo lugar,
  `leer_tecla`. Antes de esperar cada tecla guarda una copia de la pantalla; si la ventana
  cambia, restaura lo de arriba (título, datos mostrados, campos ya escritos), redibuja la
  barra al ancho nuevo, y la función que esperaba la tecla redibuja su parte de abajo en el
  nuevo lugar.
  - Menús, formularios y tablas se redibujan completos; lo escrito no se pierde.
  - Las tablas vuelven a medir sus columnas con el ancho nuevo y conservan la fila donde iban.
  - Las preguntas Sí/No, los mensajes (incluida la lista de errores) y el pie se acomodan
    siempre abajo, sin borrar lo que hay arriba.
- Se probó en el cliente real a 70x20, 80x24, 90x24, 100x30, 110x32 y 140x30: menú, inicio
  de sesión a medio escribir, tabla, *Eliminar propietario* con su confirmación, elegir
  tipo de vehículo, formulario y lista de errores.

---

## 16. Mensajes al fallar el inicio de sesión

- **Boleta o contraseña equivocada:** el mensaje sigue sin decir cuál de las dos está mal
  (así nadie puede averiguar qué boletas tienen cuenta), pero ahora explica qué revisar:
  qué escribir en "Boleta o usuario", que la contraseña distingue mayúsculas (Bloq Mayús) y
  que, si no tiene cuenta, elija *Crear cuenta*. El mensaje es igual exista o no la cuenta.
- **Errores de formato** (campo vacío, espacios o caracteres que ninguna cuenta puede tener,
  boleta de menos de 3 caracteres): el cliente los señala exactos antes de preguntar al
  servidor (`error_en_inicio_sesion` en `comun.c`), con la lista de todos los campos mal.
- La prueba automática tiene 78 casos.

---

## 17. Cerrar la ventana también limpia

- El servidor ahora atiende **SIGHUP** (la señal que llega al cerrar la ventana de la
  terminal con la X) igual que Ctrl+C: avisa a los clientes y borra la memoria compartida y
  los semáforos. Antes quedaban restos en `/dev/shm`.
- Servidor y cliente ignoran **SIGPIPE**: si su salida ya no existe (ventana cerrada o
  `./servidor | tee archivo` interrumpido), `printf` falla sin matar al programa y así
  alcanza a limpiar.
- El cliente también atiende SIGHUP y SIGTERM: se desconecta y borra su memoria.
- Probado cerrando de golpe la ventana de un cliente, la del servidor (con otro cliente
  conectado, que avisó "Se perdió la conexión") y con `| tee`: `/dev/shm` quedó vacío.

---

## 18. El historial ya no se llena a los 200 movimientos

Antes, al llegar a 200 entradas y salidas el servidor respondía *"El historial alcanzó su
capacidad máxima"* y ya no dejaba registrar; con más de 200 líneas, `movimientos.txt` ni
siquiera se podía leer. Ahora el archivo crece sin límite y solo se limita lo que viaja por
la memoria compartida:

- **Registrar entrada o salida:** el último movimiento del vehículo se busca en todo el
  archivo (`ultimo_movimiento_de_vehiculo`), así se detecta una doble entrada aunque haya
  sido hace miles de movimientos. El ID nuevo es el mayor + 1.
- **Ver historial:** el servidor manda los 200 más recientes; si hay más, el título dice
  *"(200 más recientes de 254)"*. El filtro por placa ahora lo aplica el servidor sobre
  todo el archivo (`leer_ultimos_movimientos`), así encuentra movimientos antiguos.
- **Vehículos dentro ahora:** nueva operación `LISTA_DENTRO`; el servidor revisa todo el
  historial y manda la entrada de cada vehículo que sigue dentro (`leer_vehiculos_dentro`).
- `archivos.c` lee los archivos con `recorrer_archivo`, que entrega registro por registro
  sin límite de líneas; `leer_archivo` (propietarios, vehículos, cuentas) lo usa con el
  límite de 200 de siempre.
- La prueba automática registra 253 movimientos y revisa todo lo anterior (85 casos).

Propietarios, vehículos y cuentas siguen con un máximo de 200 cada uno: al llegar, el
servidor lo avisa y no deja agregar más.
