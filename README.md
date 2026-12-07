# Sistema de Control Vehicular

Proyecto de la materia **Sistemas Operativos** – ESCOM (IPN).
Autor: Abel Pineda Godinez.

Sistema en lenguaje C para Linux (Ubuntu) que registra propietarios (alumnos,
docentes, PAAE, visitantes, etc.), sus vehículos (autos, motos, bicicletas,
scooters) y las entradas y salidas del plantel.

## Arquitectura

- Cliente–servidor **sin sockets y sin base de datos**.
- Comunicación entre procesos con **memoria compartida POSIX** y **semáforos**.
- El servidor atiende a cada cliente con un **hilo** (pthreads), hasta 16 clientes a la vez.
- Solo el servidor lee y escribe los archivos de datos y la bitácora.
- Validación de todos los campos con **expresiones regulares** (`<regex.h>`).
- Cliente con interfaz **ncurses responsiva** (se adapta al tamaño de la terminal).

## Archivos

| Archivo | Qué contiene |
|---|---|
| `comun.h` / `comun.c` | Estructuras, catálogos y todas las validaciones (las usan cliente y servidor) |
| `memoria.h` / `memoria.c` | Memoria compartida y semáforos (lado servidor y lado cliente) |
| `archivos.h` / `archivos.c` | Lectura y escritura de los archivos de datos `.txt` (solo servidor) |
| `servidor.c` | Programa servidor |
| `cliente.c` | Programa cliente (incluye la interfaz ncurses) |
| `pruebas/prueba_servidor.c` | Prueba automática del servidor |
| `Makefile` | Reglas de compilación |
| `TAREAS.md` | Lista de tareas del proyecto |
| `CAMBIOS.md` | Revisión y cambios de la versión 2 |

## Requisitos

En Ubuntu (o WSL):

```
sudo apt install build-essential libncurses-dev libcrypt-dev
```

El cliente necesita una terminal de por lo menos **80 x 24**. Si es más chica muestra
"La ventana es muy pequeña" hasta que la agranden. Se puede cambiar el tamaño de la
ventana en cualquier momento: la pantalla se redibuja sin perder lo escrito.

## Cómo compilar y ejecutar

Se compila con `make`, sin advertencias (`-Wall -Wextra -Wpedantic -Werror -std=c11`):

```
make            # compila servidor y cliente
./servidor      # en una terminal
./cliente       # en otra terminal (puede haber varios, hasta 16)
make clean      # borra los ejecutables
```

Para cerrar el servidor presiona `Ctrl+C`.

## Cuenta de administrador

La primera vez que se ejecuta el servidor (cuando no existe `usuarios.txt`)
se crea esta cuenta:

```
Usuario:    admin
Contraseña: admin
```

Si tenías datos de la versión anterior (`usuarios.dat`), al convertirlos a texto
la cuenta `admin` también queda con la contraseña `admin`. Las demás cuentas
conservan la suya. Se recomienda cambiarla en *Mi perfil*.

## Cuentas de usuario

- Cada usuario **inicia sesión con su boleta / No. de empleado / INE** y su contraseña.
  Los administradores entran con su nombre de usuario (por ejemplo `admin`).
- Cada propietario tiene **una sola cuenta**.
- ALUMNO, DOCENTE y EGRESADO usan una boleta de **10 dígitos** cuyos 4 primeros son el
  año de ingreso (por ejemplo `2023630145`). Los demás tipos: 3 o más letras o números.

### Crear cuenta y activarla

1. En "Bienvenido", elige *Crear cuenta*.
2. Elige tu tipo (alumno, docente, etc.) y escribe tu boleta.
3. Llena tus datos (nombre, apellidos, teléfono, correo, escuela) y una contraseña.
   Si tu boleta ya estaba registrada (sin cuenta), solo se te pide la contraseña.
   La cuenta queda **pendiente** y se muestra un **token** (ejemplo `K7QM-4XPA`).
4. Lleva el token y tu credencial (boleta, gafete o INE) al administrador.
5. El admin entra a *Gestión de cuentas → Validar cuenta con token*, revisa que tus datos
   coincidan con la credencial y elige:
   - *Validar datos y activar la cuenta*: desde ese momento ya puedes iniciar sesión con tu boleta.
   - *Rechazar: borrar la cuenta y también los datos*.
   - *Rechazar: borrar solo la cuenta*: los datos se quedan y la persona correcta puede
     volver a crear su cuenta con esa boleta.

Si pierdes el token, intenta iniciar sesión: se te mostrará otra vez.
Si tu boleta ya tiene una cuenta que no creaste, acude al administrador.

El administrador **no registra** propietarios ni cuentas: cada persona se registra sola.
Él valida las solicitudes, consulta la información y corrige datos
(*Propietarios → Modificar / Eliminar*, *Gestión de cuentas → Modificar / Eliminar*).
*Eliminar propietario* borra también su cuenta y sus vehículos; el historial de entradas
y salidas se conserva.

Si el admin elimina o cambia una cuenta mientras esa persona tiene la sesión abierta,
su cliente avisa *"Se cerró tu sesión"* y regresa a la pantalla de bienvenida.

## Teclas del cliente

- Flechas o números: elegir una opción
- ENTER: aceptar / siguiente campo (en el último campo de un formulario: guardar)
- TAB: siguiente campo de un formulario
- ESC: regresar (en el panel principal pregunta antes de cerrar sesión)
- Ctrl+U: borrar todo el campo
- RePág / AvPág: moverse en listas largas

## Archivos que crea el servidor

En la carpeta desde donde se ejecuta: `propietarios.txt`, `vehiculos.txt`,
`usuarios.txt`, `movimientos.txt` y la bitácora `control_vehicular.log`.
No se suben a git.

Son archivos de texto: una línea por registro y los campos separados por `|`.
La primera línea dice qué es cada columna. Ejemplo de `propietarios.txt`:

```
# id|tipo|identificador|nombre|apellidos|telefono|correo|escuela
1|0|2023630145|José|Muñoz Pérez|5512345678|jose@ipn.mx|ESCOM
```

Las contraseñas no se guardan, solo su versión protegida (`$6$...`).
Si existen los `.dat` binarios de la versión anterior, el servidor los convierte
a `.txt` al iniciar y borra los `.dat`.

## Prueba automática del servidor

```
make prueba
```

En una carpeta vacía: terminal 1 `ruta/servidor`, terminal 2
`ruta/pruebas/prueba_servidor`. Debe terminar con `FALLOS: 0`.
