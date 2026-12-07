/*
 * memoria.h
 * ---------
 * Comunicación entre procesos (IPC) con memoria compartida POSIX y semáforos.
 *
 * CÓMO SE COMUNICAN CLIENTE Y SERVIDOR
 *
 *   1. El servidor crea un "área de control" (ControlServidor) con 16 lugares
 *      (SlotCliente) y dos semáforos con nombre:
 *        - SEM_CONTROL_LOCK : candado para modificar los lugares.
 *        - SEM_NUEVO_CLIENTE: avisa al servidor que llegó un cliente.
 *
 *   2. Cada cliente crea SU PROPIA memoria (estructura Memoria) y dos semáforos
 *      (petición y respuesta), apunta sus nombres en un lugar libre y avisa.
 *
 *   3. El servidor abre esa memoria y crea un hilo para ese cliente.
 *
 *   4. Cada operación funciona así:
 *        cliente: llena Memoria  -> sem_post(peticion)   -> espera respuesta
 *        servidor: sem_wait(peticion) -> atiende -> llena Memoria -> sem_post(respuesta)
 */
#ifndef MEMORIA_H
#define MEMORIA_H

#include <semaphore.h>
#include <stdatomic.h>
#include <sys/types.h>
#include "comun.h"

/* ===================== Nombres y límites ===================== */

/* El "_v5" cambia cada vez que cambia la estructura Memoria, para que un
 * cliente de otra versión no se conecte a este servidor por error. */
#define NOMBRE_CONTROL       "/cv_control_v5"
#define SEM_CONTROL_LOCK     "/cv_control_lock_v5"
#define SEM_NUEVO_CLIENTE    "/cv_nuevo_cliente_v5"
#define MAX_CLIENTES         16
#define TAM_NOMBRE_IPC       64

/* ===================== Operaciones que el cliente puede pedir ===================== */

#define LISTA_PROPIETARIOS       2
#define BUSCAR_PROPIETARIO       3
#define ALTA_VEHICULO            4
#define LISTA_VEHICULOS          5
#define MODIFICAR_PROPIETARIO    6
#define MODIFICAR_VEHICULO       7
#define INICIAR_SESION           8
#define CERRAR_SESION            9
#define CREAR_USUARIO           10
#define LISTA_USUARIOS          11
#define REGISTRAR_MOVIMIENTO    12
#define LISTA_MOVIMIENTOS       13
#define VALIDAR_PROPIETARIO     14
#define ACTUALIZAR_MI_PERFIL    15
#define MODIFICAR_USUARIO       16
#define ELIMINAR_USUARIO        17
#define DESCONECTAR_CLIENTE     18
#define ACTUALIZAR_DATOS_PERFIL 19
#define CONSULTAR_TOKEN         20   /* Admin: ver qué cuenta pendiente tiene ese token */
#define VALIDAR_CUENTA          21   /* Admin: activar o rechazar esa cuenta */
#define ELIMINAR_PROPIETARIO    22   /* Admin: borra al propietario, su cuenta y sus vehículos */
#define LISTA_DENTRO            23   /* Admin: vehículos que siguen dentro (su entrada) */

/* Valores de "aprobar" en VALIDAR_CUENTA */
#define RECHAZAR_SOLO_CUENTA    0    /* Se borra la cuenta; los datos se quedan */
#define APROBAR_CUENTA          1
#define RECHAZAR_CON_DATOS      2    /* Se borran la cuenta y los datos (si no tiene vehículos) */

/* ===================== Roles y estados ===================== */

#define ROL_SIN_SESION 0
#define ROL_USUARIO    1
#define ROL_ADMIN      2

#define MOVIMIENTO_ENTRADA 1
#define MOVIMIENTO_SALIDA  2

#define SLOT_LIBRE     0   /* Nadie usa este lugar */
#define SLOT_PENDIENTE 1   /* Un cliente se anotó y espera al servidor */
#define SLOT_ATENDIDO  2   /* El servidor ya tiene un hilo para él */

/* ===================== Estructuras ===================== */

/* Entrada o salida de un vehículo. */
typedef struct {
    int id;
    int id_vehiculo;
    int tipo;                    /* MOVIMIENTO_ENTRADA o MOVIMIENTO_SALIDA */
    char placa[16];
    char usuario[TAM_USUARIO];   /* Quién lo registró */
    char fecha[32];              /* "AAAA-MM-DD HH:MM:SS" */
} Movimiento;

/* Memoria compartida entre UN cliente y su hilo del servidor. */
typedef struct {
    /* --- Lo que pide el cliente --- */
    int operacion;                        /* Una de las operaciones de arriba */
    Propietario propietario;
    Vehiculo vehiculo;
    char usuario[TAM_USUARIO];            /* Para iniciar sesión */
    char contrasena[TAM_CLAVE];           /* Para iniciar sesión */
    char contrasena_nueva[TAM_CLAVE];     /* Para crear/modificar cuentas */
    int rol;                              /* Respuesta de INICIAR_SESION */
    int id_propietario_sesion;            /* Respuesta de INICIAR_SESION */
    Usuario usuario_nuevo;                /* Datos de cuenta a crear/modificar */
    char usuario_objetivo[TAM_USUARIO];   /* Cuenta a modificar/eliminar */
    char token[TAM_TOKEN];                /* CONSULTAR_TOKEN / VALIDAR_CUENTA; y respuesta
                                             de CREAR_USUARIO e INICIAR_SESION si la cuenta
                                             queda pendiente */
    int aprobar;                          /* VALIDAR_CUENTA: APROBAR_CUENTA, RECHAZAR_... */
    Usuario usuarios[MAX_REGISTROS];      /* Respuesta de LISTA_USUARIOS */
    Movimiento movimiento;
    Movimiento movimientos[MAX_REGISTROS];/* Respuesta de LISTA_MOVIMIENTOS (los más recientes;
                                             filtra por movimiento.placa si no está vacía)
                                             y de LISTA_DENTRO */

    /* --- Lo que contesta el servidor --- */
    int correcto;                         /* 1 = éxito, 0 = error */
    char mensaje[TAM_MENSAJE];            /* Texto para mostrar al usuario */
    int total;                            /* Cuántos elementos tiene la lista. En
                                             VALIDAR_PROPIETARIO: 1 si la boleta ya está
                                             registrada y solo falta crear su cuenta */
    _Atomic int sesion_cerrada;           /* El servidor pone 1 cuando el admin elimina o
                                             cambia la cuenta con la que se inició sesión */
    /* LISTA_PROPIETARIOS y BUSCAR_PROPIETARIO: propietarios[0..total-1].
     * LISTA_VEHICULOS, LISTA_MOVIMIENTOS, LISTA_DENTRO y LISTA_USUARIOS además mandan
     * "datos de apoyo" para mostrar nombres: los propietarios (y en los de movimientos
     * también los vehículos) van seguidos y la lista termina en el primer
     * registro con id 0. */
    Propietario propietarios[MAX_REGISTROS];
    Vehiculo vehiculos[MAX_REGISTROS];
} Memoria;

/* Un lugar del área de control: los nombres de la memoria y semáforos de un cliente. */
typedef struct {
    int estado;                           /* SLOT_LIBRE / SLOT_PENDIENTE / SLOT_ATENDIDO */
    pid_t pid_cliente;
    char memoria[TAM_NOMBRE_IPC];
    char sem_peticion[TAM_NOMBRE_IPC];
    char sem_respuesta[TAM_NOMBRE_IPC];
} SlotCliente;

/* Área de control que crea el servidor. */
typedef struct {
    _Atomic int activo;                   /* 1 mientras el servidor funciona */
    pid_t pid_servidor;
    SlotCliente clientes[MAX_CLIENTES];
} ControlServidor;

/* Lo que el servidor necesita para atender a un cliente (uno por hilo). */
typedef struct {
    int indice_slot;
    pid_t pid_cliente;
    Memoria *memoria_cliente;
    sem_t *semaforo_peticion;
    sem_t *semaforo_respuesta;
    char nombre_memoria[TAM_NOMBRE_IPC];
    char nombre_peticion[TAM_NOMBRE_IPC];
    char nombre_respuesta[TAM_NOMBRE_IPC];
} ConexionCliente;

/* ===================== Variables globales ===================== */

/* Memoria del cliente actual. En el servidor es _Thread_local:
 * cada hilo ve la memoria de SU cliente. */
extern _Thread_local Memoria *memoria;
extern sem_t *sem_turno;       /* Cliente: un solo pedido a la vez */
extern sem_t *sem_peticion;    /* Cliente -> servidor: "ya hay pedido" */
extern sem_t *sem_respuesta;   /* Servidor -> cliente: "ya hay respuesta" */

/* ===================== Funciones del SERVIDOR ===================== */

int  servidor_crear_ipc(void);                     /* 0 = bien, -1 = error */
void servidor_destruir_ipc(void);
void servidor_avisar_cierre(void);                 /* Segura dentro de una señal */
int  servidor_esperar_conexion(int timeout_ms);    /* 1 = llegó, 0 = tiempo, -1 = error */
int  servidor_tomar_cliente(ConexionCliente *conexion); /* 1 = hay cliente, 0 = no */
void servidor_liberar_cliente(ConexionCliente *conexion);

/* ===================== Funciones del CLIENTE ===================== */

int  cliente_conectar(void);                       /* 0 = bien, -1 = error (errno) */
void cliente_desconectar(void);
int  cliente_servidor_activo(void);                /* 1 si el servidor sigue vivo */
int  cliente_esperar_respuesta(int timeout_ms);    /* 1 = llegó, 0 = tiempo, -1 = error */

/* ===================== Utilidades para ambos ===================== */

int proceso_activo(pid_t pid);
int esperar_semaforo(sem_t *semaforo, int timeout_ms);

#endif
