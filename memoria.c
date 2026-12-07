/*
 * memoria.c
 * ---------
 * Memoria compartida y semáforos (ver la explicación general en memoria.h).
 *
 * Contenido:
 *   1. Variables globales
 *   2. Utilidades (proceso_activo, esperar_semaforo)
 *   3. Lado SERVIDOR
 *   4. Lado CLIENTE
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "memoria.h"

/* ===================== Prototipos internos ===================== */

/* Servidor */
static int  hay_otro_servidor_vivo(void);
static void quitar_ipc_anterior(void);
static int  abrir_ipc_del_cliente(ConexionCliente *conexion);

/* Cliente */
static int  abrir_area_control(void);
static void cerrar_area_control(void);
static int  crear_canal_propio(void);
static int  anotarse_en_slot_libre(void);

/* Ambos */
static void cerrar_semaforo(sem_t **semaforo);

/* ===================== 1. Variables globales ===================== */

_Thread_local Memoria *memoria = NULL;
sem_t *sem_turno = NULL;
sem_t *sem_peticion = NULL;
sem_t *sem_respuesta = NULL;

/* Lo que usa el SERVIDOR */
static ControlServidor *control_servidor = NULL;
static sem_t *candado_servidor = NULL;         /* SEM_CONTROL_LOCK */
static sem_t *aviso_nuevo_servidor = NULL;     /* SEM_NUEVO_CLIENTE */
static int fd_control_servidor = -1;

/* Lo que usa el CLIENTE */
static ControlServidor *control_cliente = NULL;
static sem_t *candado_cliente = NULL;
static sem_t *aviso_nuevo_cliente = NULL;
static int fd_control_cliente = -1;
static pid_t pid_servidor_conocido = 0;
static sem_t turno_local;
static int turno_inicializado = 0;
static char nombre_memoria_propia[TAM_NOMBRE_IPC];
static char nombre_peticion_propia[TAM_NOMBRE_IPC];
static char nombre_respuesta_propia[TAM_NOMBRE_IPC];

/* ===================== 2. Utilidades ===================== */

/* 1 si el proceso con ese PID sigue existiendo. */
int proceso_activo(pid_t pid)
{
    if (pid <= 0) return 0;
    if (kill(pid, 0) == 0) return 1;   /* La señal 0 solo pregunta si existe */
    return errno == EPERM;             /* Existe, pero es de otro usuario */
}

/* Espera un semáforo como máximo timeout_ms milisegundos.
 * Devuelve 1 si se obtuvo, 0 si se acabó el tiempo, -1 si hubo error. */
int esperar_semaforo(sem_t *semaforo, int timeout_ms)
{
    if (semaforo == NULL) return -1;
    struct timespec limite;
    if (clock_gettime(CLOCK_REALTIME, &limite) == -1) return -1;
    limite.tv_sec += timeout_ms / 1000;
    limite.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (limite.tv_nsec >= 1000000000L) {
        limite.tv_sec++;
        limite.tv_nsec -= 1000000000L;
    }
    /* Se reintenta SOLO si una señal interrumpió la espera. El límite es una
     * hora fija, así que los reintentos también terminan en ese momento. */
    int resultado;
    do {
        resultado = sem_timedwait(semaforo, &limite);
    } while (resultado == -1 && errno == EINTR);

    if (resultado == 0) return 1;
    return errno == ETIMEDOUT ? 0 : -1;
}

static void cerrar_semaforo(sem_t **semaforo)
{
    if (*semaforo != NULL && *semaforo != SEM_FAILED) sem_close(*semaforo);
    *semaforo = NULL;
}

/* ===================== 3. Lado SERVIDOR ===================== */

/* Crea el área de control y los semáforos generales. */
int servidor_crear_ipc(void)
{
    fd_control_servidor = shm_open(NOMBRE_CONTROL, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd_control_servidor == -1 && errno == EEXIST) {
        /* Ya existe un área de control: ¿es de un servidor vivo o de uno que se cerró mal? */
        if (hay_otro_servidor_vivo()) return -1;
        quitar_ipc_anterior();
        fd_control_servidor = shm_open(NOMBRE_CONTROL, O_CREAT | O_EXCL | O_RDWR, 0600);
    }
    if (fd_control_servidor == -1) return -1;

    if (ftruncate(fd_control_servidor, (off_t)sizeof(ControlServidor)) == -1) {
        servidor_destruir_ipc();
        return -1;
    }
    control_servidor = mmap(NULL, sizeof(ControlServidor), PROT_READ | PROT_WRITE,
                            MAP_SHARED, fd_control_servidor, 0);
    if (control_servidor == MAP_FAILED) {
        control_servidor = NULL;
        servidor_destruir_ipc();
        return -1;
    }

    memset(control_servidor, 0, sizeof(ControlServidor));
    control_servidor->pid_servidor = getpid();
    atomic_init(&control_servidor->activo, 1);

    sem_unlink(SEM_CONTROL_LOCK);
    sem_unlink(SEM_NUEVO_CLIENTE);
    candado_servidor = sem_open(SEM_CONTROL_LOCK, O_CREAT | O_EXCL, 0600, 1);
    aviso_nuevo_servidor = sem_open(SEM_NUEVO_CLIENTE, O_CREAT | O_EXCL, 0600, 0);
    if (candado_servidor == SEM_FAILED || aviso_nuevo_servidor == SEM_FAILED) {
        servidor_destruir_ipc();
        return -1;
    }
    return 0;
}

/* Avisa a todos que el servidor se está cerrando.
 * Solo usa operaciones seguras dentro de un manejador de señal. */
void servidor_avisar_cierre(void)
{
    if (control_servidor) atomic_store_explicit(&control_servidor->activo, 0, memory_order_release);
    if (aviso_nuevo_servidor && aviso_nuevo_servidor != SEM_FAILED) sem_post(aviso_nuevo_servidor);
}

/* Cierra y borra todo lo que creó el servidor. */
void servidor_destruir_ipc(void)
{
    servidor_avisar_cierre();
    cerrar_semaforo(&candado_servidor);
    cerrar_semaforo(&aviso_nuevo_servidor);
    if (control_servidor) munmap(control_servidor, sizeof(ControlServidor));
    if (fd_control_servidor >= 0) close(fd_control_servidor);
    sem_unlink(SEM_CONTROL_LOCK);
    sem_unlink(SEM_NUEVO_CLIENTE);
    shm_unlink(NOMBRE_CONTROL);
    control_servidor = NULL;
    fd_control_servidor = -1;
}

int servidor_esperar_conexion(int timeout_ms)
{
    if (!aviso_nuevo_servidor) return -1;
    return esperar_semaforo(aviso_nuevo_servidor, timeout_ms);
}

/* Busca un cliente que se haya anotado (SLOT_PENDIENTE), lo marca como
 * atendido y abre su memoria y semáforos. Devuelve 1 si encontró uno. */
int servidor_tomar_cliente(ConexionCliente *conexion)
{
    if (!control_servidor || !conexion || !candado_servidor) return -1;

    for (int i = 0; i < MAX_CLIENTES; i++) {
        if (sem_wait(candado_servidor) == -1) return -1;
        SlotCliente *slot = &control_servidor->clientes[i];
        if (slot->estado != SLOT_PENDIENTE) {
            sem_post(candado_servidor);
            continue;
        }
        slot->estado = SLOT_ATENDIDO;
        memset(conexion, 0, sizeof(*conexion));
        conexion->indice_slot = i;
        conexion->pid_cliente = slot->pid_cliente;
        snprintf(conexion->nombre_memoria, sizeof(conexion->nombre_memoria), "%s", slot->memoria);
        snprintf(conexion->nombre_peticion, sizeof(conexion->nombre_peticion), "%s", slot->sem_peticion);
        snprintf(conexion->nombre_respuesta, sizeof(conexion->nombre_respuesta), "%s", slot->sem_respuesta);
        sem_post(candado_servidor);

        if (abrir_ipc_del_cliente(conexion) == 0) return 1;
        servidor_liberar_cliente(conexion);    /* No se pudo abrir: liberar el lugar */
    }
    return 0;
}

/* Cierra la conexión con un cliente, libera su lugar y borra sus recursos. */
void servidor_liberar_cliente(ConexionCliente *conexion)
{
    if (!conexion) return;
    cerrar_semaforo(&conexion->semaforo_peticion);
    cerrar_semaforo(&conexion->semaforo_respuesta);
    if (conexion->memoria_cliente && conexion->memoria_cliente != MAP_FAILED)
        munmap(conexion->memoria_cliente, sizeof(Memoria));

    if (control_servidor && candado_servidor && conexion->indice_slot >= 0 &&
        sem_wait(candado_servidor) == 0) {
        SlotCliente *slot = &control_servidor->clientes[conexion->indice_slot];
        if (slot->pid_cliente == conexion->pid_cliente) memset(slot, 0, sizeof(*slot));
        sem_post(candado_servidor);
    }
    if (conexion->nombre_peticion[0]) sem_unlink(conexion->nombre_peticion);
    if (conexion->nombre_respuesta[0]) sem_unlink(conexion->nombre_respuesta);
    if (conexion->nombre_memoria[0]) shm_unlink(conexion->nombre_memoria);
    memset(conexion, 0, sizeof(*conexion));
    conexion->indice_slot = -1;
}

/* Revisa si el área de control existente pertenece a un servidor que sigue vivo. */
static int hay_otro_servidor_vivo(void)
{
    int fd = shm_open(NOMBRE_CONTROL, O_RDWR, 0600);
    if (fd < 0) return 0;
    int vivo = 0;
    struct stat info;
    if (fstat(fd, &info) == 0 && info.st_size == (off_t)sizeof(ControlServidor)) {
        ControlServidor *anterior = mmap(NULL, sizeof(ControlServidor), PROT_READ | PROT_WRITE,
                                         MAP_SHARED, fd, 0);
        if (anterior != MAP_FAILED) {
            pid_t pid = anterior->pid_servidor;
            vivo = atomic_load_explicit(&anterior->activo, memory_order_acquire) && proceso_activo(pid);
            if (vivo) fprintf(stderr, "Ya existe un servidor activo (PID %ld).\n", (long)pid);
            munmap(anterior, sizeof(ControlServidor));
        }
    }
    close(fd);
    return vivo;
}

/* Borra restos de un servidor anterior que se cerró sin limpiar. */
static void quitar_ipc_anterior(void)
{
    shm_unlink(NOMBRE_CONTROL);
    sem_unlink(SEM_CONTROL_LOCK);
    sem_unlink(SEM_NUEVO_CLIENTE);
}

/* Abre la memoria y semáforos que creó el cliente. 0 = bien, -1 = error. */
static int abrir_ipc_del_cliente(ConexionCliente *conexion)
{
    int fd = shm_open(conexion->nombre_memoria, O_RDWR, 0600);
    if (fd < 0) return -1;
    struct stat info;
    if (fstat(fd, &info) == -1 || info.st_size != (off_t)sizeof(Memoria)) {
        close(fd);
        return -1;
    }
    conexion->memoria_cliente = mmap(NULL, sizeof(Memoria), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (conexion->memoria_cliente == MAP_FAILED) {
        conexion->memoria_cliente = NULL;
        return -1;
    }
    conexion->semaforo_peticion = sem_open(conexion->nombre_peticion, 0);
    conexion->semaforo_respuesta = sem_open(conexion->nombre_respuesta, 0);
    if (conexion->semaforo_peticion == SEM_FAILED || conexion->semaforo_respuesta == SEM_FAILED)
        return -1;
    return 0;
}

/* ===================== 4. Lado CLIENTE ===================== */

/* Se conecta al servidor: abre el área de control, crea su propia memoria
 * y semáforos, y se anota en un lugar libre. 0 = bien, -1 = error.
 * Si no hay lugar libre, errno queda en ENOSPC. */
int cliente_conectar(void)
{
    if (abrir_area_control() != 0) return -1;
    if (crear_canal_propio() != 0) {
        cerrar_area_control();
        return -1;
    }
    if (sem_init(&turno_local, 0, 1) == -1) {
        cliente_desconectar();
        return -1;
    }
    turno_inicializado = 1;
    sem_turno = &turno_local;

    if (anotarse_en_slot_libre() != 0) {
        int error = errno;
        cliente_desconectar();
        errno = error;
        return -1;
    }
    sem_post(aviso_nuevo_cliente);      /* "Servidor: ya me anoté" */
    return 0;
}

int cliente_servidor_activo(void)
{
    return control_cliente &&
           atomic_load_explicit(&control_cliente->activo, memory_order_acquire) &&
           proceso_activo(pid_servidor_conocido);
}

int cliente_esperar_respuesta(int timeout_ms)
{
    return esperar_semaforo(sem_respuesta, timeout_ms);
}

/* Avisa al servidor que se va y borra la memoria y semáforos propios. */
void cliente_desconectar(void)
{
    if (memoria && sem_peticion && sem_respuesta && cliente_servidor_activo()) {
        memoria->operacion = DESCONECTAR_CLIENTE;
        if (sem_post(sem_peticion) == 0) (void)esperar_semaforo(sem_respuesta, 1500);
    }
    cerrar_semaforo(&sem_peticion);
    cerrar_semaforo(&sem_respuesta);
    if (nombre_peticion_propia[0]) sem_unlink(nombre_peticion_propia);
    if (nombre_respuesta_propia[0]) sem_unlink(nombre_respuesta_propia);
    if (memoria && memoria != MAP_FAILED) munmap(memoria, sizeof(Memoria));
    if (nombre_memoria_propia[0]) shm_unlink(nombre_memoria_propia);
    if (turno_inicializado) sem_destroy(&turno_local);
    cerrar_area_control();
    memoria = NULL;
    sem_turno = NULL;
    turno_inicializado = 0;
    pid_servidor_conocido = 0;
    nombre_memoria_propia[0] = nombre_peticion_propia[0] = nombre_respuesta_propia[0] = '\0';
}

/* Abre el área de control del servidor y comprueba que el servidor esté vivo. */
static int abrir_area_control(void)
{
    fd_control_cliente = shm_open(NOMBRE_CONTROL, O_RDWR, 0600);
    if (fd_control_cliente < 0) return -1;
    struct stat info;
    if (fstat(fd_control_cliente, &info) == -1 || info.st_size != (off_t)sizeof(ControlServidor)) {
        cerrar_area_control();
        return -1;
    }
    control_cliente = mmap(NULL, sizeof(ControlServidor), PROT_READ | PROT_WRITE,
                           MAP_SHARED, fd_control_cliente, 0);
    if (control_cliente == MAP_FAILED) {
        control_cliente = NULL;
        cerrar_area_control();
        return -1;
    }
    candado_cliente = sem_open(SEM_CONTROL_LOCK, 0);
    aviso_nuevo_cliente = sem_open(SEM_NUEVO_CLIENTE, 0);
    if (candado_cliente == SEM_FAILED || aviso_nuevo_cliente == SEM_FAILED) {
        cerrar_area_control();
        return -1;
    }
    if (!atomic_load_explicit(&control_cliente->activo, memory_order_acquire) ||
        !proceso_activo(control_cliente->pid_servidor)) {
        cerrar_area_control();
        return -1;
    }
    pid_servidor_conocido = control_cliente->pid_servidor;
    return 0;
}

static void cerrar_area_control(void)
{
    cerrar_semaforo(&candado_cliente);
    cerrar_semaforo(&aviso_nuevo_cliente);
    if (control_cliente && control_cliente != MAP_FAILED) munmap(control_cliente, sizeof(ControlServidor));
    if (fd_control_cliente >= 0) close(fd_control_cliente);
    control_cliente = NULL;
    fd_control_cliente = -1;
}

/* Crea la memoria y los semáforos de petición/respuesta de este cliente.
 * Los nombres llevan el PID para que no choquen con otros clientes. */
static int crear_canal_propio(void)
{
    struct timespec ahora;
    if (clock_gettime(CLOCK_REALTIME, &ahora) == -1) return -1;

    for (int intento = 0; intento < 5; intento++) {
        long pid = (long)getpid(), marca = (long)ahora.tv_nsec;
        snprintf(nombre_memoria_propia, sizeof(nombre_memoria_propia), "/cv_m_%ld_%ld_%d", pid, marca, intento);
        snprintf(nombre_peticion_propia, sizeof(nombre_peticion_propia), "/cv_q_%ld_%ld_%d", pid, marca, intento);
        snprintf(nombre_respuesta_propia, sizeof(nombre_respuesta_propia), "/cv_r_%ld_%ld_%d", pid, marca, intento);

        int fd = shm_open(nombre_memoria_propia, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd < 0) continue;
        if (ftruncate(fd, (off_t)sizeof(Memoria)) == -1) {
            close(fd);
            shm_unlink(nombre_memoria_propia);
            continue;
        }
        memoria = mmap(NULL, sizeof(Memoria), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (memoria == MAP_FAILED) {
            memoria = NULL;
            shm_unlink(nombre_memoria_propia);
            continue;
        }
        sem_peticion = sem_open(nombre_peticion_propia, O_CREAT | O_EXCL, 0600, 0);
        sem_respuesta = sem_open(nombre_respuesta_propia, O_CREAT | O_EXCL, 0600, 0);
        if (sem_peticion == SEM_FAILED || sem_respuesta == SEM_FAILED) {
            cerrar_semaforo(&sem_peticion);
            cerrar_semaforo(&sem_respuesta);
            munmap(memoria, sizeof(Memoria));
            memoria = NULL;
            shm_unlink(nombre_memoria_propia);
            sem_unlink(nombre_peticion_propia);
            sem_unlink(nombre_respuesta_propia);
            continue;
        }
        memset(memoria, 0, sizeof(Memoria));
        return 0;
    }
    nombre_memoria_propia[0] = nombre_peticion_propia[0] = nombre_respuesta_propia[0] = '\0';
    return -1;
}

/* Escribe los nombres de este cliente en un lugar libre del área de control. */
static int anotarse_en_slot_libre(void)
{
    if (sem_wait(candado_cliente) == -1) return -1;
    if (!atomic_load_explicit(&control_cliente->activo, memory_order_acquire) ||
        !proceso_activo(control_cliente->pid_servidor)) {
        sem_post(candado_cliente);
        return -1;
    }
    int libre = -1;
    for (int i = 0; i < MAX_CLIENTES; i++) {
        if (control_cliente->clientes[i].estado == SLOT_LIBRE) { libre = i; break; }
    }
    if (libre >= 0) {
        SlotCliente *slot = &control_cliente->clientes[libre];
        slot->estado = SLOT_PENDIENTE;
        slot->pid_cliente = getpid();
        snprintf(slot->memoria, sizeof(slot->memoria), "%s", nombre_memoria_propia);
        snprintf(slot->sem_peticion, sizeof(slot->sem_peticion), "%s", nombre_peticion_propia);
        snprintf(slot->sem_respuesta, sizeof(slot->sem_respuesta), "%s", nombre_respuesta_propia);
    }
    sem_post(candado_cliente);
    if (libre < 0) {
        errno = ENOSPC;    /* Ya hay 16 clientes conectados */
        return -1;
    }
    return 0;
}
