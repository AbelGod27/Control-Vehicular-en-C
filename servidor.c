/*
 * servidor.c
 * ----------
 * Servidor del Sistema de Control Vehicular.
 *
 * Qué hace:
 *   - Crea la memoria compartida de control (memoria.c).
 *   - Por cada cliente que se conecta crea un HILO que lo atiende.
 *   - Cada hilo espera pedidos, revisa permisos, ejecuta la operación
 *     y guarda los cambios en los archivos .dat (archivos.c).
 *
 * Concurrencia:
 *   - rwlock_datos: varios hilos pueden LEER archivos al mismo tiempo,
 *     pero solo uno puede ESCRIBIR (y nadie lee mientras tanto).
 *   - mutex_log: un solo hilo escribe en la bitácora a la vez.
 *   - mutex_trabajadores + condicion_trabajadores: al cerrar, main espera
 *     a que todos los hilos terminen.
 *
 * Contenido (en este orden):
 *   1. Constantes y variables globales
 *   2. Prototipos
 *   3. main
 *   4. Hilos y conexiones
 *   5. Despacho de operaciones y permisos
 *   6. Sesión (iniciar / cerrar)
 *   7. Propietarios
 *   8. Vehículos
 *   9. Entradas y salidas
 *  10. Cuentas de usuario (incluye la activación con token)
 *  11. Contraseñas (crypt)
 *  12. Utilidades (responder, bitácora, búsquedas)
 */
#include <crypt.h>
#include <errno.h>
#include <locale.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/random.h>
#include <sys/stat.h>
#include "archivos.h"
#include "memoria.h"

/* ===================== 1. Constantes y variables globales ===================== */

/* Cuenta que se crea la primera vez (cuando usuarios.dat no existe).
 * Si cambias la contraseña aquí, cámbiala también en el README. */
#define USUARIO_ADMIN_INICIAL "admin"
#define CLAVE_ADMIN_INICIAL   "Admin-Emilio123!"

#define ARCHIVO_BITACORA      "control_vehicular.log"
#define ESPERA_PETICION_MS    1000   /* Cada cuánto revisa el hilo si el cliente sigue vivo */
#define ESPERA_CONEXION_MS    500

/* Datos de la sesión del cliente que atiende ESTE hilo. */
typedef struct {
    int rol;                         /* ROL_SIN_SESION, ROL_USUARIO o ROL_ADMIN */
    int id_propietario;              /* 0 si es administrador */
    char usuario[TAM_USUARIO];
} Sesion;

static volatile sig_atomic_t corriendo = 1;      /* Se pone en 0 con Ctrl+C */
static _Thread_local Sesion sesion;               /* Una por hilo */

static FILE *archivo_bitacora = NULL;
static pthread_rwlock_t rwlock_datos = PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t mutex_log = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t mutex_trabajadores = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condicion_trabajadores = PTHREAD_COND_INITIALIZER;
static int trabajadores_activos = 0;

/* ===================== 2. Prototipos ===================== */

/* 4. Hilos y conexiones */
static void detener(int senal);
static void aceptar_clientes_pendientes(void);
static void *atender_cliente(void *argumento);
static void sumar_trabajador(void);
static void restar_trabajador(void);
static void esperar_todos_los_trabajadores(void);
static void crear_admin_si_no_hay_usuarios(void);

/* 5. Despacho y permisos */
static void ejecutar_operacion(pid_t pid_cliente);
static const char *motivo_para_negar(int operacion);
static int sesion_sigue_valida(void);
static int operacion_solo_lectura(int operacion);

/* 6. Sesión */
static void iniciar_sesion(void);
static void cerrar_sesion(void);
static void limpiar_sesion(void);

/* 7. Propietarios */
static void alta_propietario(void);
static void lista_propietarios(void);
static void buscar_propietario(void);
static void validar_propietario_publico(void);
static void modificar_propietario(void);
static void actualizar_datos_perfil(void);

/* 8. Vehículos */
static void alta_vehiculo(void);
static void lista_vehiculos(void);
static void modificar_vehiculo(void);
static int  completar_y_revisar_placa(Vehiculo *v, const Vehiculo lista[], int total);

/* 9. Entradas y salidas */
static void registrar_movimiento(void);
static void lista_movimientos(void);

/* 10. Cuentas de usuario */
static void crear_usuario(void);
static void crear_usuario_con_clave(const char *clave);
static void lista_usuarios(void);
static void actualizar_mi_perfil(void);
static void actualizar_mi_perfil_con_clave(const char *clave);
static void modificar_usuario(void);
static void modificar_usuario_con_clave(const char *clave);
static void eliminar_usuario_solicitado(void);
static int  tomar_contrasena_nueva(char clave[TAM_CLAVE]);
static void consultar_token(void);
static void validar_cuenta(void);
static int  buscar_cuenta_pendiente(const Usuario lista[], int total, char token[TAM_TOKEN]);
static int  generar_token(const Usuario lista[], int total, char token[TAM_TOKEN]);
static void dejar_pendiente(Usuario *u, const Usuario lista[], int total, char token[TAM_TOKEN]);

/* 11. Contraseñas y números aleatorios */
static int  llenar_aleatorio(unsigned char *destino, size_t cantidad);
static int  generar_hash_clave(const char *clave, char salida[TAM_HASH]);
static int  verificar_hash_clave(const char *clave, const char *almacenado);
static unsigned long long hash_clave_legacy(const char *texto);
static int  comparar_constante(const char *a, const char *b);

/* 12. Utilidades */
static void responder(int correcto, const char *texto);
static void registrar_evento(const char *nivel, const char *mensaje);
static int  buscar_propietario_por_id(const Propietario lista[], int total, int id);
static int  buscar_propietario_por_identificador(const Propietario lista[], int total, const char *identificador);
static int  buscar_usuario(const Usuario lista[], int total, const char *nombre);
static int  buscar_usuario_sin_mayusculas(const Usuario lista[], int total, const char *nombre);
static int  contar_administradores(const Usuario lista[], int total);
static int  siguiente_id_propietario(const Propietario lista[], int total);
static int  siguiente_id_vehiculo(const Vehiculo lista[], int total);

/* ===================== 3. main ===================== */

int main(void)
{
    if (setlocale(LC_ALL, "") == NULL || MB_CUR_MAX == 1)
        setlocale(LC_ALL, "C.UTF-8");
    umask(0077);   /* Los archivos que se creen solo los puede leer este usuario */

    if (servidor_crear_ipc() == -1) {
        fprintf(stderr, "No se pudo iniciar la memoria compartida. ¿Ya hay otro servidor abierto?\n");
        return 1;
    }
    signal(SIGINT, detener);
    signal(SIGTERM, detener);

    pthread_rwlock_wrlock(&rwlock_datos);
    crear_admin_si_no_hay_usuarios();
    pthread_rwlock_unlock(&rwlock_datos);

    printf("Servidor iniciado. Esperando clientes (máximo %d). Ctrl+C para cerrar.\n", MAX_CLIENTES);
    fflush(stdout);

    while (corriendo) {
        int evento = servidor_esperar_conexion(ESPERA_CONEXION_MS);
        if (!corriendo) break;
        if (evento < 0) {
            perror("esperar cliente");
            continue;
        }
        if (evento == 1) aceptar_clientes_pendientes();
    }

    printf("Deteniendo servidor y cerrando conexiones...\n");
    esperar_todos_los_trabajadores();
    servidor_destruir_ipc();
    if (archivo_bitacora) fclose(archivo_bitacora);
    printf("Servidor terminado.\n");
    return 0;
}

/* ===================== 4. Hilos y conexiones ===================== */

/* Manejador de Ctrl+C: solo cambia una bandera y avisa (operaciones seguras). */
static void detener(int senal)
{
    (void)senal;
    corriendo = 0;
    servidor_avisar_cierre();
}

/* Crea un hilo por cada cliente que se haya anotado. */
static void aceptar_clientes_pendientes(void)
{
    ConexionCliente conexion;
    while (corriendo && servidor_tomar_cliente(&conexion) > 0) {
        ConexionCliente *copia = malloc(sizeof(*copia));
        if (!copia) {
            servidor_liberar_cliente(&conexion);
            continue;
        }
        *copia = conexion;   /* El hilo es dueño de la copia y la libera al terminar */

        pthread_t hilo;
        pid_t pid_cliente = copia->pid_cliente;
        sumar_trabajador();
        int error = pthread_create(&hilo, NULL, atender_cliente, copia);
        if (error != 0) {
            fprintf(stderr, "No se pudo crear el hilo del cliente PID %ld: %d\n", (long)pid_cliente, error);
            servidor_liberar_cliente(copia);
            free(copia);
            restar_trabajador();
            continue;
        }
        pthread_detach(hilo);
        printf("Cliente conectado (PID %ld).\n", (long)pid_cliente);
        fflush(stdout);
    }
}

/* Función de cada hilo: espera pedidos de SU cliente hasta que se desconecte. */
static void *atender_cliente(void *argumento)
{
    ConexionCliente *conexion = argumento;
    memoria = conexion->memoria_cliente;   /* "memoria" es _Thread_local */
    limpiar_sesion();

    while (corriendo && proceso_activo(conexion->pid_cliente)) {
        int llegada = esperar_semaforo(conexion->semaforo_peticion, ESPERA_PETICION_MS);
        if (llegada == 0) continue;    /* No hubo pedido: volver a revisar */
        if (llegada < 0) break;

        int operacion = memoria->operacion;
        if (operacion == DESCONECTAR_CLIENTE) {
            responder(1, "Conexión cerrada");
            sem_post(conexion->semaforo_respuesta);
            break;
        }
        if (operacion_solo_lectura(operacion)) pthread_rwlock_rdlock(&rwlock_datos);
        else                                   pthread_rwlock_wrlock(&rwlock_datos);
        ejecutar_operacion(conexion->pid_cliente);
        pthread_rwlock_unlock(&rwlock_datos);
        sem_post(conexion->semaforo_respuesta);
    }

    printf("Cliente desconectado (PID %ld).\n", (long)conexion->pid_cliente);
    fflush(stdout);
    memoria = NULL;
    servidor_liberar_cliente(conexion);
    free(conexion);
    restar_trabajador();
    return NULL;
}

static void sumar_trabajador(void)
{
    pthread_mutex_lock(&mutex_trabajadores);
    trabajadores_activos++;
    pthread_mutex_unlock(&mutex_trabajadores);
}

static void restar_trabajador(void)
{
    pthread_mutex_lock(&mutex_trabajadores);
    if (trabajadores_activos > 0) trabajadores_activos--;
    pthread_cond_broadcast(&condicion_trabajadores);
    pthread_mutex_unlock(&mutex_trabajadores);
}

static void esperar_todos_los_trabajadores(void)
{
    pthread_mutex_lock(&mutex_trabajadores);
    while (trabajadores_activos > 0)
        pthread_cond_wait(&condicion_trabajadores, &mutex_trabajadores);
    pthread_mutex_unlock(&mutex_trabajadores);
}

/* La primera vez que se ejecuta el servidor crea la cuenta de administrador. */
static void crear_admin_si_no_hay_usuarios(void)
{
    Usuario lista[MAX_REGISTROS];
    int cantidad = leer_usuarios(lista);
    if (cantidad > 0) return;
    if (cantidad < 0) {
        fprintf(stderr, "No se pudo leer %s; revisa el archivo antes de iniciar.\n", ARCHIVO_USUARIOS);
        return;
    }
    Usuario admin;
    memset(&admin, 0, sizeof(admin));
    snprintf(admin.nombre, sizeof(admin.nombre), "%s", USUARIO_ADMIN_INICIAL);
    admin.rol = ROL_ADMIN;
    if (generar_hash_clave(CLAVE_ADMIN_INICIAL, admin.clave_hash) == 0 && guardar_usuario(&admin) == 0)
        printf("Se creó la cuenta inicial \"%s\" (contraseña en el README).\n", USUARIO_ADMIN_INICIAL);
    else
        fprintf(stderr, "No se pudo crear la cuenta de administrador inicial.\n");
}

/* ===================== 5. Despacho de operaciones y permisos ===================== */

/* Revisa permisos y llama a la función de la operación pedida. */
static void ejecutar_operacion(pid_t pid_cliente)
{
    int operacion = memoria->operacion;
    const char *motivo = motivo_para_negar(operacion);

    if (motivo != NULL) {
        memset(memoria->contrasena_nueva, 0, sizeof(memoria->contrasena_nueva));
        responder(0, motivo);
    } else {
        switch (operacion) {
        case INICIAR_SESION:          iniciar_sesion(); break;
        case CERRAR_SESION:           cerrar_sesion(); break;
        case ALTA_PROPIETARIO:        alta_propietario(); break;
        case LISTA_PROPIETARIOS:      lista_propietarios(); break;
        case BUSCAR_PROPIETARIO:      buscar_propietario(); break;
        case VALIDAR_PROPIETARIO:     validar_propietario_publico(); break;
        case MODIFICAR_PROPIETARIO:   modificar_propietario(); break;
        case ACTUALIZAR_DATOS_PERFIL: actualizar_datos_perfil(); break;
        case ALTA_VEHICULO:           alta_vehiculo(); break;
        case LISTA_VEHICULOS:         lista_vehiculos(); break;
        case MODIFICAR_VEHICULO:      modificar_vehiculo(); break;
        case REGISTRAR_MOVIMIENTO:    registrar_movimiento(); break;
        case LISTA_MOVIMIENTOS:       lista_movimientos(); break;
        case CREAR_USUARIO:           crear_usuario(); break;
        case LISTA_USUARIOS:          lista_usuarios(); break;
        case ACTUALIZAR_MI_PERFIL:    actualizar_mi_perfil(); break;
        case MODIFICAR_USUARIO:       modificar_usuario(); break;
        case ELIMINAR_USUARIO:        eliminar_usuario_solicitado(); break;
        case CONSULTAR_TOKEN:         consultar_token(); break;
        case VALIDAR_CUENTA:          validar_cuenta(); break;
        default:                      responder(0, "Operación desconocida"); break;
        }
    }

    /* Mostrar en pantalla y guardar en bitácora quién hizo qué */
    char linea[TAM_MENSAJE + 96];
    snprintf(linea, sizeof(linea), "PID %ld | usuario=%s | operación %d | %s",
             (long)pid_cliente, sesion.usuario[0] ? sesion.usuario : "-", operacion,
             memoria->mensaje[0] ? memoria->mensaje : "OK");
    printf("%s\n", linea);
    fflush(stdout);
    registrar_evento(memoria->correcto ? "INFO" : "WARN", linea);
}

/* Devuelve NULL si la operación está permitida, o el motivo para negarla.
 *   - Sin sesión: solo iniciar sesión, crear cuenta (queda pendiente) y validar propietario.
 *   - Usuario normal: ver lo suyo y modificar su perfil.
 *   - Administrador: todo (incluye activar cuentas con su token). */
static const char *motivo_para_negar(int operacion)
{
    if (operacion == INICIAR_SESION || operacion == CERRAR_SESION) return NULL;

    if (sesion.rol != ROL_SIN_SESION && !sesion_sigue_valida()) {
        limpiar_sesion();
        memoria->rol = ROL_SIN_SESION;
        memoria->id_propietario_sesion = 0;
        return "Tu cuenta cambió o fue eliminada. Inicia sesión nuevamente.";
    }

    switch (sesion.rol) {
    case ROL_SIN_SESION:
        if (operacion == VALIDAR_PROPIETARIO || operacion == CREAR_USUARIO) return NULL;
        return "Debes iniciar sesión";
    case ROL_USUARIO:
        if (operacion == LISTA_PROPIETARIOS || operacion == LISTA_VEHICULOS ||
            operacion == ACTUALIZAR_MI_PERFIL || operacion == ACTUALIZAR_DATOS_PERFIL)
            return NULL;
        return "Acceso restringido: solicita apoyo al administrador";
    case ROL_ADMIN:
        return NULL;
    default:
        return "Sesión no válida";
    }
}

/* Comprueba en el archivo que la cuenta de la sesión sigue igual
 * (no la borraron ni le cambiaron el rol o el propietario). */
static int sesion_sigue_valida(void)
{
    Usuario cuentas[MAX_REGISTROS];
    int total = leer_usuarios(cuentas);
    if (total < 0) return 0;
    int i = buscar_usuario(cuentas, total, sesion.usuario);
    return i >= 0 && cuentas[i].rol == sesion.rol && cuentas[i].id_propietario == sesion.id_propietario &&
           cuentas[i].estado == CUENTA_ACTIVA;
}

/* Las operaciones que solo leen pueden ejecutarse al mismo tiempo. */
static int operacion_solo_lectura(int operacion)
{
    switch (operacion) {
    case LISTA_PROPIETARIOS:
    case BUSCAR_PROPIETARIO:
    case LISTA_VEHICULOS:
    case LISTA_USUARIOS:
    case LISTA_MOVIMIENTOS:
    case VALIDAR_PROPIETARIO:
    case CONSULTAR_TOKEN:
        return 1;
    default:
        return 0;
    }
}

/* ===================== 6. Sesión ===================== */

static void iniciar_sesion(void)
{
    Usuario lista[MAX_REGISTROS];
    terminar_texto(memoria->usuario, sizeof(memoria->usuario));
    terminar_texto(memoria->contrasena, sizeof(memoria->contrasena));
    limpiar_sesion();
    memoria->rol = ROL_SIN_SESION;
    memoria->id_propietario_sesion = 0;
    memset(memoria->token, 0, sizeof(memoria->token));

    int total = leer_usuarios(lista);
    int i = total >= 0 ? buscar_usuario(lista, total, memoria->usuario) : -1;
    int clave_correcta = i >= 0 && verificar_hash_clave(memoria->contrasena, lista[i].clave_hash);

    if (total < 0) {
        responder(0, "No se pudo leer el archivo de usuarios");
    } else if (!clave_correcta) {
        responder(0, "Usuario o contraseña incorrectos");
    } else if (strncmp(lista[i].clave_hash, "LEGACY:", 7) == 0 &&
               (generar_hash_clave(memoria->contrasena, lista[i].clave_hash) != 0 ||
                reemplazar_usuario(lista[i].nombre, &lista[i]) != 0)) {
        /* Contraseña del formato antiguo: se intenta proteger con crypt() */
        responder(0, "No se pudo actualizar la protección de la contraseña");
    } else if (lista[i].estado == CUENTA_PENDIENTE) {
        /* Contraseña correcta: solo el dueño de la cuenta llega aquí,
         * así que se le puede volver a mostrar su token. */
        char visible[TAM_TOKEN_VISIBLE];
        snprintf(memoria->token, sizeof(memoria->token), "%s", lista[i].token);
        formatear_token(lista[i].token, visible);
        char texto[TAM_MENSAJE];
        snprintf(texto, sizeof(texto), "Tu cuenta aún no está activada. Entrega el token %s al administrador.", visible);
        responder(0, texto);
    } else if (lista[i].rol == ROL_USUARIO && lista[i].id_propietario < 1) {
        responder(0, "Esta cuenta no tiene un propietario asociado. Contacta al administrador.");
    } else {
        sesion.rol = lista[i].rol;
        sesion.id_propietario = lista[i].id_propietario;
        snprintf(sesion.usuario, sizeof(sesion.usuario), "%s", lista[i].nombre);
        memoria->rol = sesion.rol;
        memoria->id_propietario_sesion = sesion.id_propietario;
        responder(1, sesion.rol == ROL_ADMIN ? "Sesión iniciada como administrador"
                                             : "Sesión iniciada como usuario");
    }
    memset(memoria->contrasena, 0, sizeof(memoria->contrasena));
}

static void cerrar_sesion(void)
{
    limpiar_sesion();
    memoria->id_propietario_sesion = 0;
    memoria->rol = ROL_SIN_SESION;
    responder(1, "Sesión cerrada");
}

static void limpiar_sesion(void)
{
    memset(&sesion, 0, sizeof(sesion));
    sesion.rol = ROL_SIN_SESION;
}

/* ===================== 7. Propietarios ===================== */

static void alta_propietario(void)
{
    Propietario p = memoria->propietario;
    Propietario lista[MAX_REGISTROS];
    char texto[TAM_MENSAJE];

    terminar_textos_propietario(&p);
    const char *error = error_en_propietario(&p);
    if (error) { responder(0, error); return; }
    convertir_mayusculas(p.identificador);

    int total = leer_propietarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    if (buscar_propietario_por_identificador(lista, total, p.identificador) >= 0) {
        snprintf(texto, sizeof(texto), "Ya existe un propietario con el identificador %s", p.identificador);
        responder(0, texto);
        return;
    }
    if (total >= MAX_REGISTROS) { responder(0, "Ya no hay espacio para más propietarios"); return; }

    p.id = siguiente_id_propietario(lista, total);
    if (guardar_propietario(&p) == -1) { responder(0, "No se pudo guardar en el archivo"); return; }
    snprintf(texto, sizeof(texto), "Propietario registrado con ID %d", p.id);
    responder(1, texto);
}

/* Admin: todos los propietarios. Usuario: solo el suyo. */
static void lista_propietarios(void)
{
    Propietario todos[MAX_REGISTROS];
    int total = leer_propietarios(todos);
    memoria->total = 0;
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    for (int i = 0; i < total; i++) {
        if (sesion.rol == ROL_ADMIN || todos[i].id == sesion.id_propietario)
            memoria->propietarios[memoria->total++] = todos[i];
    }
    responder(1, "");
}

/* Busca por identificador (boleta, etc.) y devuelve el propietario en propietarios[0]. */
static void buscar_propietario(void)
{
    Propietario lista[MAX_REGISTROS];
    terminar_texto(memoria->propietario.identificador, sizeof(memoria->propietario.identificador));
    int total = leer_propietarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    int i = buscar_propietario_por_identificador(lista, total, memoria->propietario.identificador);
    if (i < 0) { responder(0, "No existe un propietario con ese identificador"); return; }
    memoria->propietarios[0] = lista[i];
    responder(1, "Propietario encontrado");
}

/* Sin sesión: solo dice si el propietario existe (no devuelve sus datos). */
static void validar_propietario_publico(void)
{
    Propietario lista[MAX_REGISTROS];
    const char *identificador = memoria->propietario.identificador;
    terminar_texto(memoria->propietario.identificador, sizeof(memoria->propietario.identificador));
    if (!identificador_valido(identificador)) {
        responder(0, "El identificador debe tener al menos 3 caracteres alfanuméricos");
        return;
    }
    int total = leer_propietarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    if (buscar_propietario_por_identificador(lista, total, identificador) >= 0)
        responder(1, "Propietario verificado");
    else
        responder(0, "No existe ese propietario. Pide al administrador que lo registre primero.");
}

static void modificar_propietario(void)
{
    Propietario p = memoria->propietario;
    Propietario lista[MAX_REGISTROS];
    terminar_textos_propietario(&p);

    int total = leer_propietarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    if (buscar_propietario_por_id(lista, total, p.id) < 0) {
        responder(0, "No existe un propietario con ese ID");
        return;
    }
    const char *error = error_en_propietario(&p);
    if (error) { responder(0, error); return; }
    convertir_mayusculas(p.identificador);

    int repetido = buscar_propietario_por_identificador(lista, total, p.identificador);
    if (repetido >= 0 && lista[repetido].id != p.id) {
        responder(0, "Ese identificador ya pertenece a otro propietario");
        return;
    }
    if (actualizar_propietario(&p) == -1) { responder(0, "No se pudo actualizar el archivo"); return; }
    responder(1, "Propietario actualizado correctamente");
}

/* Un usuario normal cambia SUS datos personales (no el tipo ni el identificador). */
static void actualizar_datos_perfil(void)
{
    if (sesion.rol != ROL_USUARIO || sesion.id_propietario < 1) {
        responder(0, "Esta cuenta no tiene un propietario asociado para modificar");
        return;
    }
    Propietario lista[MAX_REGISTROS];
    int total = leer_propietarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    int i = buscar_propietario_por_id(lista, total, sesion.id_propietario);
    if (i < 0) { responder(0, "No se encontró tu perfil de propietario"); return; }

    /* Se parte del registro guardado y solo se cambian los campos permitidos */
    Propietario entrada = memoria->propietario;
    terminar_textos_propietario(&entrada);
    Propietario cambiado = lista[i];
    snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", entrada.nombre);
    snprintf(cambiado.apellidos, sizeof(cambiado.apellidos), "%s", entrada.apellidos);
    snprintf(cambiado.telefono, sizeof(cambiado.telefono), "%s", entrada.telefono);
    snprintf(cambiado.correo, sizeof(cambiado.correo), "%s", entrada.correo);
    snprintf(cambiado.escuela, sizeof(cambiado.escuela), "%s", entrada.escuela);

    const char *error = error_en_propietario(&cambiado);
    if (error) { responder(0, error); return; }
    if (actualizar_propietario(&cambiado) != 0) {
        responder(0, "No se pudieron guardar los datos personales");
        return;
    }
    responder(1, "Tus datos personales se actualizaron correctamente");
}

/* ===================== 8. Vehículos ===================== */

static void alta_vehiculo(void)
{
    Vehiculo v = memoria->vehiculo;
    Vehiculo lista[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    char texto[TAM_MENSAJE];

    terminar_textos_vehiculo(&v);
    const char *error = error_en_vehiculo(&v);
    if (error) { responder(0, error); return; }

    int num_propietarios = leer_propietarios(propietarios);
    int total = leer_vehiculos(lista);
    if (num_propietarios < 0 || total < 0) {
        responder(0, "No se pudieron leer los archivos de vehículos o propietarios");
        return;
    }
    if (buscar_propietario_por_id(propietarios, num_propietarios, v.id_propietario) < 0) {
        responder(0, "El propietario no existe");
        return;
    }
    if (total >= MAX_REGISTROS) { responder(0, "Ya no hay espacio para más vehículos"); return; }

    v.id = siguiente_id_vehiculo(lista, total);
    if (!completar_y_revisar_placa(&v, lista, total)) return;   /* Ya respondió el error */
    if (guardar_vehiculo(&v) == -1) { responder(0, "No se pudo guardar en el archivo"); return; }
    snprintf(texto, sizeof(texto), "Vehículo registrado con placa %s (ID %d)", v.placa, v.id);
    responder(1, texto);
}

/* Admin: todos. Usuario: solo los suyos.
 * Además llena propietarios[id - 1] para que el cliente muestre el nombre del dueño. */
static void lista_vehiculos(void)
{
    Vehiculo todos[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    int total = leer_vehiculos(todos);
    int num_propietarios = leer_propietarios(propietarios);
    memoria->total = 0;
    if (total < 0 || num_propietarios < 0) {
        responder(0, "No se pudieron leer los archivos de vehículos o propietarios");
        return;
    }
    memset(memoria->propietarios, 0, sizeof(memoria->propietarios));
    for (int i = 0; i < num_propietarios; i++) {
        int id = propietarios[i].id;
        if (id >= 1 && id <= MAX_REGISTROS && (sesion.rol == ROL_ADMIN || id == sesion.id_propietario))
            memoria->propietarios[id - 1] = propietarios[i];
    }
    for (int i = 0; i < total; i++) {
        if (sesion.rol == ROL_ADMIN || todos[i].id_propietario == sesion.id_propietario)
            memoria->vehiculos[memoria->total++] = todos[i];
    }
    responder(1, "");
}

static void modificar_vehiculo(void)
{
    Vehiculo v = memoria->vehiculo;
    Vehiculo lista[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    terminar_textos_vehiculo(&v);

    int total = leer_vehiculos(lista);
    int num_propietarios = leer_propietarios(propietarios);
    if (total < 0 || num_propietarios < 0) {
        responder(0, "No se pudieron leer los archivos de vehículos o propietarios");
        return;
    }
    int existe = 0;
    for (int i = 0; i < total; i++) if (lista[i].id == v.id) existe = 1;
    if (!existe) { responder(0, "No existe un vehículo con ese ID"); return; }
    if (buscar_propietario_por_id(propietarios, num_propietarios, v.id_propietario) < 0) {
        responder(0, "El propietario no existe");
        return;
    }
    const char *error = error_en_vehiculo(&v);
    if (error) { responder(0, error); return; }
    if (!completar_y_revisar_placa(&v, lista, total)) return;
    if (actualizar_vehiculo(&v) == -1) { responder(0, "No se pudo actualizar el archivo"); return; }
    responder(1, "Vehículo actualizado correctamente");
}

/* Si no tiene placa, genera una (IPN-0001). La pasa a mayúsculas y revisa que
 * no la tenga OTRO vehículo. Devuelve 1 si todo bien; si no, responde el error. */
static int completar_y_revisar_placa(Vehiculo *v, const Vehiculo lista[], int total)
{
    if (v->placa[0] == '\0') snprintf(v->placa, sizeof(v->placa), "IPN-%04d", v->id);
    convertir_mayusculas(v->placa);
    for (int i = 0; i < total; i++) {
        if (lista[i].id != v->id && strcasecmp(lista[i].placa, v->placa) == 0) {
            char texto[TAM_MENSAJE];
            snprintf(texto, sizeof(texto), "La placa %s ya está registrada en otro vehículo", v->placa);
            responder(0, texto);
            return 0;
        }
    }
    return 1;
}

/* ===================== 9. Entradas y salidas ===================== */

static void registrar_movimiento(void)
{
    Movimiento m = memoria->movimiento;
    Vehiculo vehiculos[MAX_REGISTROS];
    Movimiento historial[MAX_REGISTROS];
    terminar_texto(m.placa, sizeof(m.placa));

    if (m.tipo != MOVIMIENTO_ENTRADA && m.tipo != MOVIMIENTO_SALIDA) {
        responder(0, "Tipo de movimiento no válido");
        return;
    }
    if (m.id_vehiculo < 1 && m.placa[0] == '\0') {
        responder(0, "Debes proporcionar una placa o ID de vehículo");
        return;
    }
    if (m.placa[0] != '\0' && !placa_valida(m.placa)) {
        responder(0, "La placa indicada no tiene un formato válido");
        return;
    }

    /* 1) Encontrar el vehículo por ID o por placa */
    int num_vehiculos = leer_vehiculos(vehiculos), encontrado = 0;
    if (num_vehiculos < 0) { responder(0, "No se pudo leer el archivo de vehículos"); return; }
    for (int i = 0; i < num_vehiculos && !encontrado; i++) {
        if ((m.id_vehiculo > 0 && vehiculos[i].id == m.id_vehiculo) ||
            (m.placa[0] != '\0' && strcasecmp(vehiculos[i].placa, m.placa) == 0)) {
            m.id_vehiculo = vehiculos[i].id;
            snprintf(m.placa, sizeof(m.placa), "%s", vehiculos[i].placa);
            encontrado = 1;
        }
    }
    if (!encontrado) { responder(0, "No existe un vehículo con esa placa o ID"); return; }

    /* 2) Revisar si el vehículo está dentro (su último movimiento fue entrada) */
    int total = leer_movimientos(historial);
    if (total < 0) { responder(0, "No se pudo leer el historial de movimientos"); return; }
    if (total >= MAX_REGISTROS) { responder(0, "El historial alcanzó su capacidad máxima"); return; }
    int esta_dentro = 0;
    for (int i = total - 1; i >= 0; i--) {
        if (historial[i].id_vehiculo == m.id_vehiculo) {
            esta_dentro = historial[i].tipo == MOVIMIENTO_ENTRADA;
            break;
        }
    }
    if (m.tipo == MOVIMIENTO_ENTRADA && esta_dentro) {
        responder(0, "El vehículo ya se encuentra dentro");
        return;
    }
    if (m.tipo == MOVIMIENTO_SALIDA && !esta_dentro) {
        responder(0, "El vehículo no tiene una entrada registrada");
        return;
    }

    /* 3) Completar fecha y usuario, y guardar */
    m.id = total + 1;
    time_t ahora = time(NULL);
    struct tm fecha;
    localtime_r(&ahora, &fecha);
    strftime(m.fecha, sizeof(m.fecha), "%Y-%m-%d %H:%M:%S", &fecha);
    snprintf(m.usuario, sizeof(m.usuario), "%s", sesion.usuario);
    if (guardar_movimiento(&m) != 0) { responder(0, "No se pudo guardar el movimiento"); return; }

    char texto[TAM_MENSAJE];
    snprintf(texto, sizeof(texto), "%s registrada: %s",
             m.tipo == MOVIMIENTO_ENTRADA ? "Entrada" : "Salida", m.placa);
    responder(1, texto);
}

static void lista_movimientos(void)
{
    memoria->total = leer_movimientos(memoria->movimientos);
    if (memoria->total < 0) {
        memoria->total = 0;
        responder(0, "No se pudo leer el historial de movimientos");
        return;
    }
    responder(1, "");
}

/* ===================== 10. Cuentas de usuario ===================== */

/* Copia la contraseña nueva que mandó el cliente y la BORRA de la memoria
 * compartida. Devuelve 0 si venía sin terminar (formato no válido). */
static int tomar_contrasena_nueva(char clave[TAM_CLAVE])
{
    int valida = memchr(memoria->contrasena_nueva, '\0', sizeof(memoria->contrasena_nueva)) != NULL;
    snprintf(clave, TAM_CLAVE, "%s", valida ? memoria->contrasena_nueva : "");
    memset(memoria->contrasena_nueva, 0, sizeof(memoria->contrasena_nueva));
    return valida;
}

/* Crear cuenta (sin sesión o por el admin). Siempre crea ROL_USUARIO.
 *   - Si la crea el admin: queda ACTIVA de una vez.
 *   - Si la crea alguien sin sesión: queda PENDIENTE con un token. La persona
 *     lleva el token y su credencial al admin, que comprueba que de verdad es
 *     el propietario y la activa (CONSULTAR_TOKEN + VALIDAR_CUENTA). Así nadie
 *     puede usar la boleta de otra persona para ver sus datos. */
static void crear_usuario(void)
{
    char clave[TAM_CLAVE];
    if (!tomar_contrasena_nueva(clave)) responder(0, "La contraseña tiene un formato no válido");
    else crear_usuario_con_clave(clave);
    memset(clave, 0, sizeof(clave));
}

static void crear_usuario_con_clave(const char *clave)
{
    Usuario nuevo = memoria->usuario_nuevo;
    Usuario lista[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    char token[TAM_TOKEN] = "";
    memset(memoria->token, 0, sizeof(memoria->token));
    terminar_texto(nuevo.nombre, sizeof(nuevo.nombre));
    nuevo.estado = CUENTA_ACTIVA;
    memset(nuevo.token, 0, sizeof(nuevo.token));
    terminar_texto(memoria->propietario.identificador, sizeof(memoria->propietario.identificador));

    if (nuevo.rol != ROL_USUARIO) { responder(0, "Rol no válido para una cuenta nueva"); return; }
    if (!nombre_usuario_valido(nuevo.nombre)) {
        responder(0, "Nombre de usuario: 4 a 31 letras, números, punto, guion o guion bajo");
        return;
    }
    if (!contrasena_cumple_requisitos(clave)) {
        responder(0, "La contraseña necesita 8+ caracteres con mayúscula, minúscula, número y símbolo");
        return;
    }

    int total = leer_usuarios(lista);
    int num_propietarios = leer_propietarios(propietarios);
    if (total < 0 || num_propietarios < 0) {
        responder(0, "No se pudieron leer los archivos de usuarios o propietarios");
        return;
    }
    int dueno = buscar_propietario_por_identificador(propietarios, num_propietarios,
                                                     memoria->propietario.identificador);
    if (dueno < 0) {
        responder(0, "No existe ese propietario. Verifica el identificador o pide al administrador que lo registre.");
        return;
    }
    nuevo.id_propietario = propietarios[dueno].id;
    if (generar_hash_clave(clave, nuevo.clave_hash) != 0) {
        responder(0, "No se pudo generar la protección de la contraseña");
        return;
    }

    int existente = buscar_usuario_sin_mayusculas(lista, total, nuevo.nombre);
    if (existente >= 0) {
        /* Caso especial: cuenta antigua sin propietario -> se vincula */
        if (lista[existente].rol == ROL_USUARIO && lista[existente].id_propietario < 1) {
            Usuario vinculada = lista[existente];
            vinculada.id_propietario = nuevo.id_propietario;
            snprintf(vinculada.clave_hash, sizeof(vinculada.clave_hash), "%s", nuevo.clave_hash);
            if (sesion.rol != ROL_ADMIN) dejar_pendiente(&vinculada, lista, total, token);
            if (sesion.rol != ROL_ADMIN && token[0] == '\0') {
                responder(0, "No se pudo generar el token de activación");
            } else if (reemplazar_usuario(lista[existente].nombre, &vinculada) != 0) {
                responder(0, "No se pudo actualizar la cuenta anterior");
            } else {
                snprintf(memoria->token, sizeof(memoria->token), "%s", token);
                responder(1, token[0] ? "Cuenta vinculada. Falta que el administrador la active con tu token."
                                      : "Cuenta anterior vinculada al propietario correctamente");
            }
            return;
        }
        responder(0, "Ese nombre de usuario ya existe");
        return;
    }
    if (total >= MAX_REGISTROS) { responder(0, "Ya no hay espacio para más cuentas"); return; }
    if (sesion.rol != ROL_ADMIN) {
        dejar_pendiente(&nuevo, lista, total, token);
        if (token[0] == '\0') { responder(0, "No se pudo generar el token de activación"); return; }
    }
    if (guardar_usuario(&nuevo) == -1) { responder(0, "No se pudo guardar el usuario"); return; }
    snprintf(memoria->token, sizeof(memoria->token), "%s", token);
    responder(1, token[0] ? "Cuenta creada. Falta que el administrador la active con tu token."
                          : "Cuenta creada y activada correctamente");
}

/* Marca la cuenta como PENDIENTE con un token nuevo y lo copia en token
 * (queda vacío si no se pudo generar). */
static void dejar_pendiente(Usuario *u, const Usuario lista[], int total, char token[TAM_TOKEN])
{
    token[0] = '\0';
    if (generar_token(lista, total, token) != 0) { token[0] = '\0'; return; }
    u->estado = CUENTA_PENDIENTE;
    snprintf(u->token, sizeof(u->token), "%s", token);
}

/* Genera un token aleatorio que no tenga ninguna otra cuenta. 0 = bien. */
static int generar_token(const Usuario lista[], int total, char token[TAM_TOKEN])
{
    const size_t letras = strlen(alfabeto_token);
    for (int intento = 0; intento < 10; intento++) {
        unsigned char aleatorio[LONGITUD_TOKEN];
        if (llenar_aleatorio(aleatorio, sizeof(aleatorio)) != 0) return -1;
        for (int i = 0; i < LONGITUD_TOKEN; i++) token[i] = alfabeto_token[aleatorio[i] % letras];
        token[LONGITUD_TOKEN] = '\0';
        int repetido = 0;
        for (int i = 0; i < total && !repetido; i++) repetido = strcmp(lista[i].token, token) == 0;
        if (!repetido) return 0;
    }
    return -1;
}

/* Devuelve la posición de la cuenta PENDIENTE con ese token, o -1.
 * Antes deja el token en su forma normal (mayúsculas, sin guion). */
static int buscar_cuenta_pendiente(const Usuario lista[], int total, char token[TAM_TOKEN])
{
    char escrito[TAM_TOKEN];
    terminar_texto(token, TAM_TOKEN);
    snprintf(escrito, sizeof(escrito), "%s", token);
    if (!normalizar_token(escrito, token)) return -1;
    for (int i = 0; i < total; i++)
        if (lista[i].estado == CUENTA_PENDIENTE && comparar_constante(lista[i].token, token)) return i;
    return -1;
}

/* Admin: muestra a qué cuenta y propietario corresponde un token, para
 * compararlo con la credencial de la persona antes de activarla. */
static void consultar_token(void)
{
    Usuario lista[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    int total = leer_usuarios(lista);
    int num_propietarios = leer_propietarios(propietarios);
    if (total < 0 || num_propietarios < 0) {
        responder(0, "No se pudieron leer los archivos de usuarios o propietarios");
        return;
    }
    int i = buscar_cuenta_pendiente(lista, total, memoria->token);
    if (i < 0) { responder(0, "No hay ninguna cuenta pendiente con ese token"); return; }

    memoria->usuario_nuevo = lista[i];
    memset(memoria->usuario_nuevo.clave_hash, 0, sizeof(memoria->usuario_nuevo.clave_hash));
    memset(&memoria->propietario, 0, sizeof(memoria->propietario));
    int dueno = buscar_propietario_por_id(propietarios, num_propietarios, lista[i].id_propietario);
    if (dueno >= 0) memoria->propietario = propietarios[dueno];
    responder(1, "");
}

/* Admin: activa (aprobar = 1) o rechaza y elimina (aprobar = 0) la cuenta
 * pendiente con ese token. */
static void validar_cuenta(void)
{
    Usuario lista[MAX_REGISTROS];
    char texto[TAM_MENSAJE];
    int total = leer_usuarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de usuarios"); return; }
    int i = buscar_cuenta_pendiente(lista, total, memoria->token);
    if (i < 0) { responder(0, "No hay ninguna cuenta pendiente con ese token"); return; }

    if (memoria->aprobar) {
        Usuario activada = lista[i];
        activada.estado = CUENTA_ACTIVA;
        memset(activada.token, 0, sizeof(activada.token));
        if (reemplazar_usuario(lista[i].nombre, &activada) != 0) { responder(0, "No se pudo activar la cuenta"); return; }
        snprintf(texto, sizeof(texto), "Cuenta \"%s\" activada. Ya puede iniciar sesión.", lista[i].nombre);
    } else {
        if (eliminar_usuario(lista[i].nombre) != 0) { responder(0, "No se pudo eliminar la cuenta"); return; }
        snprintf(texto, sizeof(texto), "Solicitud rechazada: la cuenta \"%s\" se eliminó.", lista[i].nombre);
    }
    responder(1, texto);
}

/* Admin: lista de cuentas SIN las contraseñas protegidas ni los tokens. */
static void lista_usuarios(void)
{
    memoria->total = leer_usuarios(memoria->usuarios);
    if (memoria->total < 0) {
        memoria->total = 0;
        responder(0, "No se pudo leer el archivo de usuarios");
        return;
    }
    for (int i = 0; i < memoria->total; i++) {
        memset(memoria->usuarios[i].clave_hash, 0, sizeof(memoria->usuarios[i].clave_hash));
        memset(memoria->usuarios[i].token, 0, sizeof(memoria->usuarios[i].token));   /* Lo trae la persona */
    }
    responder(1, "");
}

/* Cualquier usuario cambia SU nombre de cuenta y/o contraseña. */
static void actualizar_mi_perfil(void)
{
    char clave[TAM_CLAVE];
    if (!tomar_contrasena_nueva(clave)) responder(0, "La contraseña tiene un formato no válido");
    else actualizar_mi_perfil_con_clave(clave);
    memset(clave, 0, sizeof(clave));
}

static void actualizar_mi_perfil_con_clave(const char *clave)
{
    Usuario lista[MAX_REGISTROS];
    char nuevo_nombre[TAM_USUARIO];
    terminar_texto(memoria->usuario_nuevo.nombre, sizeof(memoria->usuario_nuevo.nombre));

    int total = leer_usuarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de usuarios"); return; }
    int yo = buscar_usuario(lista, total, sesion.usuario);
    if (yo < 0) { responder(0, "No se encontró tu cuenta. Vuelve a iniciar sesión."); return; }

    /* Nombre vacío = conservar el actual */
    snprintf(nuevo_nombre, sizeof(nuevo_nombre), "%s",
             memoria->usuario_nuevo.nombre[0] ? memoria->usuario_nuevo.nombre : sesion.usuario);
    if (!nombre_usuario_valido(nuevo_nombre)) {
        responder(0, "Nombre de usuario: 4 a 31 letras, números, punto, guion o guion bajo");
        return;
    }
    int repetido = buscar_usuario_sin_mayusculas(lista, total, nuevo_nombre);
    if (repetido >= 0 && repetido != yo) { responder(0, "Ese nombre de usuario ya está ocupado"); return; }

    Usuario cambiado = lista[yo];
    snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", nuevo_nombre);
    if (clave[0] != '\0') {   /* Contraseña vacía = conservar la actual */
        if (!contrasena_cumple_requisitos(clave) || generar_hash_clave(clave, cambiado.clave_hash) != 0) {
            responder(0, "La contraseña no cumple los requisitos o no pudo protegerse");
            return;
        }
    }
    if (reemplazar_usuario(lista[yo].nombre, &cambiado) != 0) {
        responder(0, "No se pudo guardar la modificación del perfil");
        return;
    }
    snprintf(sesion.usuario, sizeof(sesion.usuario), "%s", nuevo_nombre);
    responder(1, "Tu cuenta se actualizó correctamente");
}

/* Admin: cambia nombre, rol, propietario y/o contraseña de cualquier cuenta. */
static void modificar_usuario(void)
{
    char clave[TAM_CLAVE];
    if (!tomar_contrasena_nueva(clave)) responder(0, "La contraseña tiene un formato no válido");
    else modificar_usuario_con_clave(clave);
    memset(clave, 0, sizeof(clave));
}

static void modificar_usuario_con_clave(const char *clave)
{
    Usuario lista[MAX_REGISTROS];
    terminar_texto(memoria->usuario_objetivo, sizeof(memoria->usuario_objetivo));
    terminar_texto(memoria->usuario_nuevo.nombre, sizeof(memoria->usuario_nuevo.nombre));
    const char *nuevo_nombre = memoria->usuario_nuevo.nombre;
    int nuevo_rol = memoria->usuario_nuevo.rol;

    int total = leer_usuarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de usuarios"); return; }
    int objetivo = buscar_usuario(lista, total, memoria->usuario_objetivo);
    if (objetivo < 0) { responder(0, "No existe esa cuenta"); return; }
    Usuario cambiado = lista[objetivo];

    /* Nombre */
    if (nuevo_nombre[0] != '\0') {
        if (!nombre_usuario_valido(nuevo_nombre)) { responder(0, "El nuevo nombre de usuario no es válido"); return; }
        int repetido = buscar_usuario_sin_mayusculas(lista, total, nuevo_nombre);
        if (repetido >= 0 && repetido != objetivo) { responder(0, "Ese nombre de usuario ya está ocupado"); return; }
        snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", nuevo_nombre);
    }

    /* Rol */
    if (nuevo_rol != ROL_ADMIN && nuevo_rol != ROL_USUARIO) { responder(0, "Selecciona un rol válido"); return; }
    if (strcmp(lista[objetivo].nombre, sesion.usuario) == 0 && nuevo_rol != ROL_ADMIN) {
        responder(0, "No puedes cambiar tu propia cuenta de administrador a usuario normal");
        return;
    }
    if (cambiado.rol == ROL_ADMIN && nuevo_rol != ROL_ADMIN && contar_administradores(lista, total) <= 1) {
        responder(0, "No puedes quitar el último administrador del sistema");
        return;
    }
    cambiado.rol = nuevo_rol;

    /* Propietario asociado (solo para usuarios normales) */
    if (nuevo_rol == ROL_ADMIN) {
        cambiado.id_propietario = 0;
    } else {
        Propietario propietarios[MAX_REGISTROS];
        int num_propietarios = leer_propietarios(propietarios);
        if (num_propietarios < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
        if (buscar_propietario_por_id(propietarios, num_propietarios, memoria->usuario_nuevo.id_propietario) < 0) {
            responder(0, "Ese ID no corresponde a un propietario registrado");
            return;
        }
        cambiado.id_propietario = memoria->usuario_nuevo.id_propietario;
    }

    /* Contraseña (vacía = conservar) */
    if (clave[0] != '\0') {
        if (!contrasena_cumple_requisitos(clave) || generar_hash_clave(clave, cambiado.clave_hash) != 0) {
            responder(0, "La contraseña nueva no cumple los requisitos o no pudo protegerse");
            return;
        }
    }

    char nombre_anterior[TAM_USUARIO];
    snprintf(nombre_anterior, sizeof(nombre_anterior), "%s", lista[objetivo].nombre);
    if (reemplazar_usuario(nombre_anterior, &cambiado) != 0) {
        responder(0, "No se pudo guardar la modificación de la cuenta");
        return;
    }
    if (strcmp(nombre_anterior, sesion.usuario) == 0)   /* El admin se renombró a sí mismo */
        snprintf(sesion.usuario, sizeof(sesion.usuario), "%s", cambiado.nombre);
    responder(1, "Cuenta actualizada correctamente");
}

static void eliminar_usuario_solicitado(void)
{
    Usuario lista[MAX_REGISTROS];
    terminar_texto(memoria->usuario_objetivo, sizeof(memoria->usuario_objetivo));
    int total = leer_usuarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de usuarios"); return; }
    int objetivo = buscar_usuario(lista, total, memoria->usuario_objetivo);
    if (objetivo < 0) { responder(0, "No existe esa cuenta"); return; }
    if (strcmp(lista[objetivo].nombre, sesion.usuario) == 0) {
        responder(0, "No puedes eliminar la cuenta con la que iniciaste sesión");
        return;
    }
    if (lista[objetivo].rol == ROL_ADMIN && contar_administradores(lista, total) <= 1) {
        responder(0, "No puedes eliminar el último administrador del sistema");
        return;
    }
    if (eliminar_usuario(lista[objetivo].nombre) != 0) { responder(0, "No se pudo eliminar la cuenta"); return; }
    responder(1, "Cuenta eliminada correctamente");
}

/* ===================== 11. Contraseñas y números aleatorios ===================== */

/* Llena destino con bytes aleatorios seguros del sistema. 0 = bien. */
static int llenar_aleatorio(unsigned char *destino, size_t cantidad)
{
    size_t recibido = 0;
    while (recibido < cantidad) {
        ssize_t n = getrandom(destino + recibido, cantidad - recibido, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        recibido += (size_t)n;
    }
    return 0;
}

/* Protege la contraseña con SHA-512 (crypt "$6$") y una "sal" aleatoria. */
static int generar_hash_clave(const char *clave, char salida[TAM_HASH])
{
    static const char alfabeto[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned char aleatorio[16];
    if (llenar_aleatorio(aleatorio, sizeof(aleatorio)) != 0) return -1;
    char sal[17];
    for (size_t i = 0; i < 16; i++) sal[i] = alfabeto[aleatorio[i] & 63U];
    sal[16] = '\0';

    char configuracion[64];
    if (snprintf(configuracion, sizeof(configuracion), "$6$rounds=200000$%s$", sal) >= (int)sizeof(configuracion))
        return -1;
    struct crypt_data datos;
    memset(&datos, 0, sizeof(datos));
    char *resultado = crypt_r(clave, configuracion, &datos);   /* crypt_r es segura con hilos */
    int correcto = resultado && resultado[0] != '*' && strlen(resultado) < TAM_HASH;
    if (correcto) snprintf(salida, TAM_HASH, "%s", resultado);
    memset(&datos, 0, sizeof(datos));
    memset(aleatorio, 0, sizeof(aleatorio));
    return correcto ? 0 : -1;
}

/* 1 si la contraseña coincide con la guardada. */
static int verificar_hash_clave(const char *clave, const char *almacenado)
{
    if (strncmp(almacenado, "$6$", 3) == 0) {
        struct crypt_data datos;
        memset(&datos, 0, sizeof(datos));
        char *resultado = crypt_r(clave, almacenado, &datos);
        int correcto = resultado && comparar_constante(resultado, almacenado);
        memset(&datos, 0, sizeof(datos));
        return correcto;
    }
    if (strncmp(almacenado, "LEGACY:", 7) == 0) {
        unsigned long long esperado = 0;
        if (sscanf(almacenado + 7, "%16llX", &esperado) != 1) return 0;
        return hash_clave_legacy(clave) == esperado;
    }
    return 0;
}

/* Hash antiguo (FNV-1a). Solo para cuentas creadas con la versión anterior. */
static unsigned long long hash_clave_legacy(const char *texto)
{
    unsigned long long h = 1469598103934665603ULL;
    while (*texto) { h ^= (unsigned char)*texto++; h *= 1099511628211ULL; }
    return h;
}

/* Compara sin terminar antes de tiempo (evita adivinar por el tiempo de respuesta). */
static int comparar_constante(const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    if (na != nb) return 0;
    unsigned char diferencia = 0;
    for (size_t i = 0; i < na; i++) diferencia |= (unsigned char)(a[i] ^ b[i]);
    return diferencia == 0;
}

/* ===================== 12. Utilidades ===================== */

/* Escribe el resultado en la memoria compartida para que lo lea el cliente. */
static void responder(int correcto, const char *texto)
{
    memoria->correcto = correcto;
    snprintf(memoria->mensaje, sizeof(memoria->mensaje), "%s", texto != NULL ? texto : "");
}

/* Agrega una línea con fecha a la bitácora (control_vehicular.log). */
static void registrar_evento(const char *nivel, const char *mensaje)
{
    pthread_mutex_lock(&mutex_log);
    if (!archivo_bitacora) {
        archivo_bitacora = fopen(ARCHIVO_BITACORA, "a");
        if (archivo_bitacora) (void)fchmod(fileno(archivo_bitacora), S_IRUSR | S_IWUSR);
    }
    if (archivo_bitacora) {
        time_t ahora = time(NULL);
        struct tm fecha;
        char texto_fecha[32] = "(sin fecha)";
        if (localtime_r(&ahora, &fecha)) strftime(texto_fecha, sizeof(texto_fecha), "%Y-%m-%d %H:%M:%S", &fecha);
        fprintf(archivo_bitacora, "%s %-5s %s\n", texto_fecha, nivel, mensaje);
        fflush(archivo_bitacora);
    }
    pthread_mutex_unlock(&mutex_log);
}

/* Las funciones buscar_* devuelven la POSICIÓN en la lista, o -1 si no está. */

static int buscar_propietario_por_id(const Propietario lista[], int total, int id)
{
    for (int i = 0; i < total; i++) if (lista[i].id == id) return i;
    return -1;
}

static int buscar_propietario_por_identificador(const Propietario lista[], int total, const char *identificador)
{
    for (int i = 0; i < total; i++)
        if (strcasecmp(lista[i].identificador, identificador) == 0) return i;
    return -1;
}

/* Exacta: para iniciar sesión y encontrar la cuenta. */
static int buscar_usuario(const Usuario lista[], int total, const char *nombre)
{
    for (int i = 0; i < total; i++) if (strcmp(lista[i].nombre, nombre) == 0) return i;
    return -1;
}

/* Sin distinguir mayúsculas: para evitar cuentas "Juan" y "juan" a la vez. */
static int buscar_usuario_sin_mayusculas(const Usuario lista[], int total, const char *nombre)
{
    for (int i = 0; i < total; i++) if (strcasecmp(lista[i].nombre, nombre) == 0) return i;
    return -1;
}

static int contar_administradores(const Usuario lista[], int total)
{
    int cuantos = 0;
    for (int i = 0; i < total; i++) if (lista[i].rol == ROL_ADMIN) cuantos++;
    return cuantos;
}

/* El siguiente id es el mayor + 1 (no se repite aunque falten registros). */
static int siguiente_id_propietario(const Propietario lista[], int total)
{
    int mayor = 0;
    for (int i = 0; i < total; i++) if (lista[i].id > mayor) mayor = lista[i].id;
    return mayor + 1;
}

static int siguiente_id_vehiculo(const Vehiculo lista[], int total)
{
    int mayor = 0;
    for (int i = 0; i < total; i++) if (lista[i].id > mayor) mayor = lista[i].id;
    return mayor + 1;
}
