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
| `archivos.h` / `archivos.c` | Lectura y escritura de los `.dat` (solo servidor) |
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

La primera vez que se ejecuta el servidor (cuando no existe `usuarios.dat`)
se crea esta cuenta:

```
Usuario:    admin
Contraseña: Admin-Emilio123!
```

Si ya tenías un `usuarios.dat` creado con la versión anterior, la contraseña
de admin sigue siendo la de antes (`AdminCV2026!`). Para usar la nueva, borra
`usuarios.dat` antes de iniciar el servidor.

## Crear cuenta y activarla

1. En "Bienvenido", elige *Crear cuenta*. El propietario ya debe estar registrado por el admin.
2. Al terminar, la cuenta queda **pendiente** y se muestra un **token** (ejemplo `K7QM-4XPA`).
3. Lleva el token y tu credencial (boleta, gafete o INE) al administrador.
4. El admin entra a *Gestión de cuentas → Validar cuenta con token*, revisa que los datos
   coincidan y activa la cuenta. Desde ese momento ya puedes iniciar sesión.

Si pierdes el token, intenta iniciar sesión: se te mostrará otra vez.
Las cuentas que crea el administrador quedan activas de una vez.

## Teclas del cliente

- Flechas o números: elegir una opción
- ENTER: aceptar / siguiente campo (en el último campo de un formulario: guardar)
- TAB: siguiente campo de un formulario
- ESC: regresar (en el panel principal pregunta antes de cerrar sesión)
- Ctrl+U: borrar todo el campo
- RePág / AvPág: moverse en listas largas

## Archivos que crea el servidor

En la carpeta desde donde se ejecuta: `propietarios.dat`, `vehiculos.dat`,
`usuarios.dat`, `movimientos.dat` (registros binarios de tamaño fijo) y la
bitácora `control_vehicular.log`. No se suben a git.

## Prueba automática del servidor

```
make prueba
```

En una carpeta vacía: terminal 1 `ruta/servidor`, terminal 2
`ruta/pruebas/prueba_servidor`. Debe terminar con `FALLOS: 0`.
