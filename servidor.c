/*
 * servidor.c
 * ----------
 * Servidor del Sistema de Control Vehicular.
 *
 * Qué hace:
 *   - Crea la memoria compartida de control (memoria.c).
 *   - Por cada cliente que se conecta crea un HILO que lo atiende.
 *   - Cada hilo espera pedidos, revisa permisos, ejecuta la operación
 *     y guarda los cambios en los archivos de texto .txt (archivos.c).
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

/* Cuenta que se crea la primera vez (cuando usuarios.txt no existe).
 * Si cambias la contraseña aquí, cámbiala también en el README. */
#define USUARIO_ADMIN_INICIAL "admin"
#define CLAVE_ADMIN_INICIAL   "admin"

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

/* Sesiones abiertas de TODOS los clientes (una por lugar del área de control).
 * Sirve para cerrar la sesión de una cuenta que el admin elimina o cambia
 * mientras esa persona está conectada. */
typedef struct {
    Memoria *memoria;                /* NULL si el lugar está libre */
    Sesion sesion;
} SesionAbierta;
static SesionAbierta sesiones_abiertas[MAX_CLIENTES];
static pthread_mutex_t mutex_sesiones = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int mi_lugar = -1;           /* Lugar del cliente de este hilo */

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
static void restablecer_clave_admin(void);
static void ajustar_cuentas_a_boleta(void);

/* 5. Despacho y permisos */
static void ejecutar_operacion(pid_t pid_cliente);
static const char *motivo_para_negar(int operacion);
static int sesion_sigue_valida(void);
static int cuenta_sigue_igual(const Usuario cuentas[], int total, const Sesion *s);
static void publicar_mi_sesion(void);
static void cerrar_sesiones_invalidas(void);
static int operacion_solo_lectura(int operacion);

/* 6. Sesión */
static void iniciar_sesion(void);
static void cerrar_sesion(void);
static void limpiar_sesion(void);

/* 7. Propietarios */
static void lista_propietarios(void);
static void buscar_propietario(void);
static void validar_propietario_publico(void);
static void modificar_propietario(void);
static void eliminar_propietario_solicitado(void);
static void actualizar_datos_perfil(void);

/* 8. Vehículos */
static void alta_vehiculo(void);
static void lista_vehiculos(void);
static void modificar_vehiculo(void);
static int  completar_y_revisar_placa(Vehiculo *v, const Vehiculo lista[], int total);

/* 9. Entradas y salidas */
static void registrar_movimiento(void);
static void lista_movimientos(void);
static void lista_dentro(void);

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
static int  buscar_cuenta_de_propietario(const Usuario lista[], int total, int id_propietario);
static int  nombre_ocupado_por_otra(const Usuario lista[], int total, const char *nombre, int excepto);
static int  contar_administradores(const Usuario lista[], int total);
static int  propietario_pendiente(int id_propietario);
static int  llenar_datos_de_apoyo(int con_vehiculos);
static int  propietario_sin_vehiculos(int id_propietario);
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
    signal(SIGINT, detener);    /* Ctrl+C */
    signal(SIGTERM, detener);   /* kill */
    signal(SIGHUP, detener);    /* Se cerró la ventana de la terminal */
    signal(SIGPIPE, SIG_IGN);   /* Si la salida ya no existe, printf falla sin matar al servidor
                                 * y así alcanza a borrar la memoria compartida */

    /* Datos de versiones anteriores (.dat binarios) -> archivos de texto */
    int usuarios_convertidos = 0;
    int convertidos = convertir_archivos_dat(&usuarios_convertidos);
    if (convertidos < 0) {
        fprintf(stderr, "Revisa los archivos .dat antes de iniciar el servidor.\n");
        servidor_destruir_ipc();
        return 1;
    }
    if (convertidos > 0)
        printf("Se convirtieron %d archivos .dat a texto (.txt).\n", convertidos);

    pthread_rwlock_wrlock(&rwlock_datos);
    if (usuarios_convertidos) restablecer_clave_admin();
    crear_admin_si_no_hay_usuarios();
    ajustar_cuentas_a_boleta();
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
    mi_lugar = conexion->indice_slot;
    publicar_mi_sesion();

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
    pthread_mutex_lock(&mutex_sesiones);
    memset(&sesiones_abiertas[mi_lugar], 0, sizeof(sesiones_abiertas[mi_lugar]));
    pthread_mutex_unlock(&mutex_sesiones);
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

/* Al pasar los usuarios de .dat a .txt, la cuenta "admin" toma la contraseña
 * inicial del README (las demás cuentas conservan la suya). */
static void restablecer_clave_admin(void)
{
    Usuario lista[MAX_REGISTROS];
    int total = leer_usuarios(lista);
    int i = total > 0 ? buscar_usuario_sin_mayusculas(lista, total, USUARIO_ADMIN_INICIAL) : -1;
    if (i < 0 || lista[i].rol != ROL_ADMIN) return;
    Usuario cambiado = lista[i];
    if (generar_hash_clave(CLAVE_ADMIN_INICIAL, cambiado.clave_hash) == 0 &&
        reemplazar_usuario(lista[i].nombre, &cambiado) == 0)
        printf("La cuenta \"%s\" ahora usa la contraseña del README.\n", lista[i].nombre);
    else
        fprintf(stderr, "No se pudo cambiar la contraseña de \"%s\".\n", lista[i].nombre);
}

/* Las cuentas de usuario se identifican con la boleta de su propietario y
 * cada propietario tiene UNA sola cuenta. Al iniciar, el servidor ajusta un
 * archivo de usuarios creado con una versión anterior:
 *   - Si un propietario tiene varias cuentas, se conserva la primera ACTIVA
 *     (o la primera pendiente si no hay activas) y las demás se eliminan.
 *   - El nombre de cada cuenta de usuario pasa a ser la boleta.
 * Todo lo que cambia se avisa en la terminal. */
static void ajustar_cuentas_a_boleta(void)
{
    Usuario lista[MAX_REGISTROS], quedan[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    int conservar[MAX_REGISTROS] = {0};
    int dueno_ocupado[MAX_REGISTROS + 1] = {0};
    int total = leer_usuarios(lista);
    int num_propietarios = leer_propietarios(propietarios);
    if (total <= 0 || num_propietarios < 0) return;

    /* 1) Una cuenta por propietario: primero se reparten las activas, luego las pendientes */
    const int pasadas[2] = { CUENTA_ACTIVA, CUENTA_PENDIENTE };
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < total; i++) {
            if (lista[i].estado != pasadas[k]) continue;
            int id = lista[i].id_propietario;
            if (lista[i].rol != ROL_USUARIO || id < 1 || id > MAX_REGISTROS) {
                conservar[i] = 1;
            } else if (dueno_ocupado[id]) {
                printf("Aviso: se eliminó la cuenta \"%s\" porque su propietario (ID %d) ya tiene otra.\n",
                       lista[i].nombre, id);
            } else {
                dueno_ocupado[id] = 1;
                conservar[i] = 1;
            }
        }
    }
    int n = 0;
    for (int i = 0; i < total; i++) if (conservar[i]) quedan[n++] = lista[i];
    int cambios = n != total;

    /* 2) El nombre de cada cuenta de usuario es la boleta de su propietario */
    for (int i = 0; i < n; i++) {
        if (quedan[i].rol != ROL_USUARIO) continue;
        int dueno = buscar_propietario_por_id(propietarios, num_propietarios, quedan[i].id_propietario);
        if (dueno < 0 || strcmp(quedan[i].nombre, propietarios[dueno].identificador) == 0) continue;
        if (nombre_ocupado_por_otra(quedan, n, propietarios[dueno].identificador, i)) {
            printf("Aviso: la cuenta \"%s\" no se pudo renombrar a %s (ese nombre ya existe).\n",
                   quedan[i].nombre, propietarios[dueno].identificador);
            continue;
        }
        printf("La cuenta \"%s\" ahora inicia sesión con la boleta %s.\n",
               quedan[i].nombre, propietarios[dueno].identificador);
        snprintf(quedan[i].nombre, sizeof(quedan[i].nombre), "%s", propietarios[dueno].identificador);
        cambios = 1;
    }
    if (cambios && guardar_todos_los_usuarios(quedan, n) != 0)
        fprintf(stderr, "No se pudieron guardar los ajustes de las cuentas.\n");
}

/* ===================== 5. Despacho de operaciones y permisos ===================== */

/* Revisa permisos y llama a la función de la operación pedida. */
static void ejecutar_operacion(pid_t pid_cliente)
{
    int operacion = memoria->operacion;
    const char *motivo = motivo_para_negar(operacion);
    char usuario_al_pedir[TAM_USUARIO];   /* Para la bitácora: al cerrar sesión ya no hay usuario */
    snprintf(usuario_al_pedir, sizeof(usuario_al_pedir), "%s", sesion.usuario);

    if (motivo != NULL) {
        memset(memoria->contrasena_nueva, 0, sizeof(memoria->contrasena_nueva));
        responder(0, motivo);
    } else {
        switch (operacion) {
        case INICIAR_SESION:          iniciar_sesion(); break;
        case CERRAR_SESION:           cerrar_sesion(); break;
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
        case LISTA_DENTRO:            lista_dentro(); break;
        case CREAR_USUARIO:           crear_usuario(); break;
        case LISTA_USUARIOS:          lista_usuarios(); break;
        case ACTUALIZAR_MI_PERFIL:    actualizar_mi_perfil(); break;
        case MODIFICAR_USUARIO:       modificar_usuario(); break;
        case ELIMINAR_USUARIO:        eliminar_usuario_solicitado(); break;
        case CONSULTAR_TOKEN:         consultar_token(); break;
        case VALIDAR_CUENTA:          validar_cuenta(); break;
        case ELIMINAR_PROPIETARIO:    eliminar_propietario_solicitado(); break;
        default:                      responder(0, "Operación desconocida"); break;
        }
    }
    publicar_mi_sesion();
    /* Si el admin cambió datos, las sesiones de cuentas eliminadas o cambiadas se cierran */
    if (sesion.rol == ROL_ADMIN && memoria->correcto && !operacion_solo_lectura(operacion))
        cerrar_sesiones_invalidas();

    /* Mostrar en pantalla y guardar en bitácora quién hizo qué */
    const char *quien = sesion.usuario[0] ? sesion.usuario : usuario_al_pedir;
    char linea[TAM_MENSAJE + 96];
    snprintf(linea, sizeof(linea), "PID %ld | usuario=%s | operación %d | %s",
             (long)pid_cliente, quien[0] ? quien : "-", operacion,
             memoria->mensaje[0] ? memoria->mensaje : "OK");
    for (char *c = linea; *c != '\0'; c++)
        if (*c == '\n') *c = ' ';   /* Los errores vienen en varias líneas */
    printf("%s\n", linea);
    fflush(stdout);
    registrar_evento(memoria->correcto ? "INFO" : "WARN", linea);
}

/* Devuelve NULL si la operación está permitida, o el motivo para negarla.
 *   - Sin sesión: solo iniciar sesión, revisar si una boleta está libre y
 *     crear cuenta con sus datos (queda pendiente hasta que el admin la valida).
 *   - Usuario normal: ver lo suyo y modificar su perfil.
 *   - Administrador: todo menos crear cuentas (las crea cada persona y él las
 *     valida con su token). */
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
        if (operacion == CREAR_USUARIO)
            return "Cada persona crea su cuenta desde \"Crear cuenta\", sin iniciar sesión";
        return NULL;
    default:
        return "Sesión no válida";
    }
}

/* Comprueba en el archivo que la cuenta de la sesión sigue igual
 * (no la borraron ni le cambiaron el nombre, el rol o el propietario). */
static int sesion_sigue_valida(void)
{
    Usuario cuentas[MAX_REGISTROS];
    int total = leer_usuarios(cuentas);
    return total >= 0 && cuenta_sigue_igual(cuentas, total, &sesion);
}

static int cuenta_sigue_igual(const Usuario cuentas[], int total, const Sesion *s)
{
    int i = buscar_usuario(cuentas, total, s->usuario);
    return i >= 0 && cuentas[i].rol == s->rol && cuentas[i].id_propietario == s->id_propietario &&
           cuentas[i].estado == CUENTA_ACTIVA;
}

/* Copia la sesión de este hilo a la lista de sesiones abiertas. */
static void publicar_mi_sesion(void)
{
    if (mi_lugar < 0 || mi_lugar >= MAX_CLIENTES) return;
    pthread_mutex_lock(&mutex_sesiones);
    sesiones_abiertas[mi_lugar].memoria = memoria;
    sesiones_abiertas[mi_lugar].sesion = sesion;
    pthread_mutex_unlock(&mutex_sesiones);
}

/* Avisa a cada cliente cuya cuenta ya no existe o cambió: su cliente lo
 * detecta (memoria->sesion_cerrada) y regresa a la pantalla de bienvenida. */
static void cerrar_sesiones_invalidas(void)
{
    Usuario cuentas[MAX_REGISTROS];
    int total = leer_usuarios(cuentas);
    if (total < 0) return;
    pthread_mutex_lock(&mutex_sesiones);
    for (int i = 0; i < MAX_CLIENTES; i++) {
        SesionAbierta *abierta = &sesiones_abiertas[i];
        if (i == mi_lugar || abierta->memoria == NULL || abierta->sesion.rol == ROL_SIN_SESION) continue;
        if (!cuenta_sigue_igual(cuentas, total, &abierta->sesion)) {
            abierta->memoria->sesion_cerrada = 1;
            printf("Se cerró la sesión de \"%s\": su cuenta fue eliminada o cambió.\n", abierta->sesion.usuario);
            memset(&abierta->sesion, 0, sizeof(abierta->sesion));
            abierta->sesion.rol = ROL_SIN_SESION;
        }
    }
    pthread_mutex_unlock(&mutex_sesiones);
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
    case LISTA_DENTRO:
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
    memoria->sesion_cerrada = 0;
    memset(memoria->token, 0, sizeof(memoria->token));

    int total = leer_usuarios(lista);
    /* Se entra con la boleta (usuarios) o con el nombre de la cuenta (administradores).
     * No importan mayúsculas: los nombres no se repiten ni ignorándolas. */
    int i = total >= 0 ? buscar_usuario_sin_mayusculas(lista, total, memoria->usuario) : -1;
    int clave_correcta = i >= 0 && verificar_hash_clave(memoria->contrasena, lista[i].clave_hash);

    if (total < 0) {
        responder(0, "No se pudo leer el archivo de usuarios");
    } else if (!clave_correcta) {
        /* Mensaje común a propósito: no revela si la cuenta existe */
        responder(0, "No coinciden la boleta (o usuario) y la contraseña.\n"
                     "Revisa:\n"
                     "- Usuarios entran con su boleta / No. de empleado / INE; administradores, con su nombre de usuario.\n"
                     "- La contraseña distingue mayúsculas y minúsculas (revisa Bloq Mayús).\n"
                     "- Si aún no tienes cuenta, elige \"Crear cuenta\".");
    } else if (strncmp(lista[i].clave_hash, "LEGACY:", 7) == 0 &&
               (generar_hash_clave(memoria->contrasena, lista[i].clave_hash) != 0 ||
                reemplazar_usuario(lista[i].nombre, &lista[i]) != 0)) {
        /* Contraseña del formato antiguo: se intenta proteger con crypt() */
        responder(0, "No se pudo actualizar la protección de la contraseña");
    } else if (lista[i].estado == CUENTA_PENDIENTE) {
        /* Contraseña correcta: solo el dueño de la cuenta llega aquí,
         * así que se le puede volver a mostrar su token. */
        char visible[TAM_TOKEN_VISIBLE];
        snprintf(memoria->usuario, sizeof(memoria->usuario), "%s", lista[i].nombre);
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
        snprintf(memoria->usuario, sizeof(memoria->usuario), "%s", lista[i].nombre);   /* Como está guardado */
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

/* Sin sesión, paso 1 de "Crear cuenta": revisa que la boleta tenga el formato
 * del tipo elegido y que no tenga cuenta (no devuelve datos).
 *   total = 0: nadie la ha registrado (la persona escribirá sus datos).
 *   total = 1: ya está registrada sin cuenta (solo falta la contraseña). */
static void validar_propietario_publico(void)
{
    Propietario lista[MAX_REGISTROS];
    Usuario cuentas[MAX_REGISTROS];
    memoria->total = 0;
    const char *identificador = memoria->propietario.identificador;
    int tipo = memoria->propietario.tipo;
    terminar_texto(memoria->propietario.identificador, sizeof(memoria->propietario.identificador));
    if (tipo < 0 || tipo >= NUM_TIPOS_PROPIETARIO) { responder(0, "Tipo: elige uno de la lista."); return; }
    const char *error = error_en_boleta(tipo, identificador);
    if (error) { responder(0, error); return; }
    int total = leer_propietarios(lista);
    int num_cuentas = leer_usuarios(cuentas);
    if (total < 0 || num_cuentas < 0) { responder(0, "No se pudieron leer los archivos de propietarios o usuarios"); return; }
    int i = buscar_propietario_por_identificador(lista, total, identificador);
    if (i < 0) {
        responder(1, "Boleta disponible");
    } else if (buscar_cuenta_de_propietario(cuentas, num_cuentas, lista[i].id) >= 0) {
        responder(0, "Esa boleta ya tiene una cuenta. Si no la creaste tú, acude al administrador.");
    } else {
        memoria->total = 1;
        responder(1, "Tu boleta ya está registrada: solo falta crear tu contraseña");
    }
}

static void modificar_propietario(void)
{
    Propietario p = memoria->propietario;
    Propietario lista[MAX_REGISTROS];
    Usuario cuentas[MAX_REGISTROS];
    terminar_textos_propietario(&p);

    int total = leer_propietarios(lista);
    int num_cuentas = leer_usuarios(cuentas);
    if (total < 0 || num_cuentas < 0) { responder(0, "No se pudieron leer los archivos de propietarios o usuarios"); return; }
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
    /* Su cuenta (si tiene) se llama como la boleta: se renombra junto con ella */
    int cuenta = buscar_cuenta_de_propietario(cuentas, num_cuentas, p.id);
    int renombrar = cuenta >= 0 && strcmp(cuentas[cuenta].nombre, p.identificador) != 0;
    if (renombrar && nombre_ocupado_por_otra(cuentas, num_cuentas, p.identificador, cuenta)) {
        responder(0, "Esa boleta coincide con el nombre de otra cuenta");
        return;
    }
    if (actualizar_propietario(&p) == -1) { responder(0, "No se pudo actualizar el archivo"); return; }
    if (renombrar) {
        Usuario renombrada = cuentas[cuenta];
        snprintf(renombrada.nombre, sizeof(renombrada.nombre), "%s", p.identificador);
        if (reemplazar_usuario(cuentas[cuenta].nombre, &renombrada) != 0) {
            responder(0, "Propietario actualizado, pero no se pudo cambiar la boleta de su cuenta");
            return;
        }
        responder(1, "Propietario actualizado. Su cuenta ahora inicia sesión con la nueva boleta.");
        return;
    }
    responder(1, "Propietario actualizado correctamente");
}

/* Admin: borra al propietario, su cuenta (si tiene) y sus vehículos.
 * El historial de entradas y salidas se conserva (guarda la placa). */
static void eliminar_propietario_solicitado(void)
{
    Propietario lista[MAX_REGISTROS];
    Usuario cuentas[MAX_REGISTROS];
    char texto[TAM_MENSAJE];
    int total = leer_propietarios(lista);
    int num_cuentas = leer_usuarios(cuentas);
    if (total < 0 || num_cuentas < 0) { responder(0, "No se pudieron leer los archivos de propietarios o usuarios"); return; }
    int i = buscar_propietario_por_id(lista, total, memoria->propietario.id);
    if (i < 0) { responder(0, "No existe un propietario con ese ID"); return; }

    int cuenta = buscar_cuenta_de_propietario(cuentas, num_cuentas, lista[i].id);
    if (cuenta >= 0 && eliminar_usuario(cuentas[cuenta].nombre) != 0) { responder(0, "No se pudo eliminar su cuenta"); return; }
    int vehiculos = eliminar_vehiculos_de_propietario(lista[i].id);
    if (vehiculos < 0) { responder(0, "No se pudieron eliminar sus vehículos"); return; }
    if (eliminar_propietario(lista[i].id) != 0) { responder(0, "No se pudo eliminar el propietario"); return; }
    snprintf(texto, sizeof(texto), "Propietario %s eliminado%s y %d vehículo(s).", lista[i].identificador,
             cuenta >= 0 ? " con su cuenta" : "", vehiculos);
    responder(1, texto);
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
        char texto[96];
        snprintf(texto, sizeof(texto), "No existe un propietario con el ID %d", v.id_propietario);
        responder(0, texto);
        return;
    }
    if (propietario_pendiente(v.id_propietario)) {
        responder(0, "Ese propietario aún no está validado: valida primero su cuenta con el token");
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
 * Además manda los propietarios (datos de apoyo) para mostrar el nombre del dueño. */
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
    int n = 0;
    for (int i = 0; i < num_propietarios; i++)
        if (sesion.rol == ROL_ADMIN || propietarios[i].id == sesion.id_propietario)
            memoria->propietarios[n++] = propietarios[i];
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
    if (!existe) {
        char texto[96];
        snprintf(texto, sizeof(texto), "No existe un vehículo con el ID %d", v.id);
        responder(0, texto);
        return;
    }
    if (buscar_propietario_por_id(propietarios, num_propietarios, v.id_propietario) < 0) {
        char texto[96];
        snprintf(texto, sizeof(texto), "No existe un propietario con el ID %d", v.id_propietario);
        responder(0, texto);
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

    /* 2) Revisar si el vehículo está dentro (su último movimiento fue entrada).
     *    Se busca en TODO el historial: no tiene límite de registros. */
    Movimiento anterior;
    int id_mayor = 0;
    int tiene_anterior = ultimo_movimiento_de_vehiculo(m.id_vehiculo, &anterior, &id_mayor);
    if (tiene_anterior < 0) { responder(0, "No se pudo leer el historial de movimientos"); return; }
    int esta_dentro = tiene_anterior && anterior.tipo == MOVIMIENTO_ENTRADA;
    if (m.tipo == MOVIMIENTO_ENTRADA && esta_dentro) {
        char texto[TAM_MENSAJE];
        snprintf(texto, sizeof(texto), "El vehículo %s ya está dentro: entró el %s y no tiene salida registrada.",
                 m.placa, anterior.fecha);
        responder(0, texto);
        return;
    }
    if (m.tipo == MOVIMIENTO_SALIDA && !esta_dentro) {
        char texto[TAM_MENSAJE];
        if (!tiene_anterior)
            snprintf(texto, sizeof(texto), "El vehículo %s no está dentro: nunca ha registrado una entrada.", m.placa);
        else
            snprintf(texto, sizeof(texto), "El vehículo %s no está dentro: su última salida fue el %s.", m.placa, anterior.fecha);
        responder(0, texto);
        return;
    }

    /* 3) Completar fecha y usuario, y guardar */
    m.id = id_mayor + 1;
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

/* Los movimientos más recientes (hasta MAX_REGISTROS), de las placas que
 * contienen movimiento.placa si viene escrita. Si hay más, el mensaje dice
 * cuántos se muestran de cuántos. */
static void lista_movimientos(void)
{
    char filtro[sizeof(memoria->movimiento.placa)];
    int coincidencias = 0;
    terminar_texto(memoria->movimiento.placa, sizeof(memoria->movimiento.placa));
    snprintf(filtro, sizeof(filtro), "%s", memoria->movimiento.placa);
    memoria->total = leer_ultimos_movimientos(memoria->movimientos, filtro, &coincidencias);
    if (memoria->total < 0) {
        memoria->total = 0;
        responder(0, "No se pudo leer el historial de movimientos");
        return;
    }
    /* Vehículos y dueños, para mostrar el tipo y el dueño de cada movimiento */
    if (!llenar_datos_de_apoyo(1)) { responder(0, "No se pudieron leer los vehículos o propietarios"); return; }
    char texto[TAM_MENSAJE] = "";
    if (coincidencias > memoria->total)
        snprintf(texto, sizeof(texto), "%d más recientes de %d", memoria->total, coincidencias);
    responder(1, texto);
}

/* Vehículos que siguen dentro: la entrada de cada uno, buscada en todo el historial. */
static void lista_dentro(void)
{
    Vehiculo vehiculos[MAX_REGISTROS];
    int num_vehiculos = leer_vehiculos(vehiculos);
    memoria->total = num_vehiculos < 0 ? -1 : leer_vehiculos_dentro(vehiculos, num_vehiculos, memoria->movimientos);
    if (memoria->total < 0) {
        memoria->total = 0;
        responder(0, "No se pudo leer el historial de movimientos o los vehículos");
        return;
    }
    if (!llenar_datos_de_apoyo(1)) { responder(0, "No se pudieron leer los vehículos o propietarios"); return; }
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

/* Crear cuenta (solo sin sesión). La persona escribe SUS datos de propietario
 * y una contraseña. Se guardan los datos y una cuenta ROL_USUARIO PENDIENTE,
 * con la boleta como nombre y un token. Si la boleta ya estaba registrada y
 * no tiene cuenta, la cuenta se liga a ese registro (los datos escritos se
 * ignoran: se conservan los guardados). La persona lleva el token y su
 * credencial al admin, que revisa los datos y los valida (CONSULTAR_TOKEN +
 * VALIDAR_CUENTA). Si los rechaza, se borran la cuenta y los datos. */
static void crear_usuario(void)
{
    char clave[TAM_CLAVE];
    if (!tomar_contrasena_nueva(clave)) responder(0, "La contraseña tiene un formato no válido");
    else crear_usuario_con_clave(clave);
    memset(clave, 0, sizeof(clave));
}

static void crear_usuario_con_clave(const char *clave)
{
    Usuario nuevo;
    Usuario lista[MAX_REGISTROS];
    Propietario propietarios[MAX_REGISTROS];
    Propietario dueno = memoria->propietario;
    char token[TAM_TOKEN] = "";
    memset(&nuevo, 0, sizeof(nuevo));
    memset(memoria->token, 0, sizeof(memoria->token));

    if (memoria->usuario_nuevo.rol != ROL_USUARIO) { responder(0, "Rol no válido para una cuenta nueva"); return; }
    const char *error_clave = error_en_contrasena(clave);
    if (error_clave) { responder(0, error_clave); return; }
    terminar_textos_propietario(&dueno);

    int total = leer_usuarios(lista);
    int num_propietarios = leer_propietarios(propietarios);
    if (total < 0 || num_propietarios < 0) {
        responder(0, "No se pudieron leer los archivos de usuarios o propietarios");
        return;
    }
    int registrado = buscar_propietario_por_identificador(propietarios, num_propietarios, dueno.identificador);
    if (registrado >= 0) {
        if (buscar_cuenta_de_propietario(lista, total, propietarios[registrado].id) >= 0) {
            responder(0, "Esa boleta ya tiene una cuenta. Si no la creaste tú, acude al administrador.");
            return;
        }
        dueno = propietarios[registrado];   /* Reclama su registro: no se guardan datos nuevos */
    } else {
        const char *error = error_en_propietario(&dueno);
        if (error) { responder(0, error); return; }
        convertir_mayusculas(dueno.identificador);
        if (num_propietarios >= MAX_REGISTROS) { responder(0, "Ya no hay espacio para más propietarios"); return; }
        dueno.id = siguiente_id_propietario(propietarios, num_propietarios);
    }
    if (nombre_ocupado_por_otra(lista, total, dueno.identificador, -1)) {
        responder(0, "Esa boleta coincide con el nombre de otra cuenta. Acude al administrador.");
        return;
    }
    if (total >= MAX_REGISTROS) { responder(0, "Ya no hay espacio para más cuentas"); return; }

    snprintf(nuevo.nombre, sizeof(nuevo.nombre), "%s", dueno.identificador);
    nuevo.rol = ROL_USUARIO;
    nuevo.id_propietario = dueno.id;
    if (generar_hash_clave(clave, nuevo.clave_hash) != 0) {
        responder(0, "No se pudo generar la protección de la contraseña");
        return;
    }
    dejar_pendiente(&nuevo, lista, total, token);
    if (token[0] == '\0') { responder(0, "No se pudo generar el token de activación"); return; }
    if (registrado < 0 && guardar_propietario(&dueno) == -1) { responder(0, "No se pudieron guardar tus datos"); return; }
    if (guardar_usuario(&nuevo) == -1) {
        if (registrado < 0) (void)eliminar_propietario(dueno.id);   /* No dejar datos sin cuenta */
        responder(0, "No se pudo guardar el usuario");
        return;
    }

    snprintf(memoria->usuario_nuevo.nombre, sizeof(memoria->usuario_nuevo.nombre), "%s", nuevo.nombre);
    snprintf(memoria->token, sizeof(memoria->token), "%s", token);
    responder(1, "Solicitud registrada. Falta que el administrador valide tus datos con tu token.");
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

/* Admin: activa (APROBAR_CUENTA) o rechaza la cuenta pendiente con ese token.
 * RECHAZAR_SOLO_CUENTA borra la cuenta y deja los datos del propietario;
 * RECHAZAR_CON_DATOS borra también los datos (si no tienen vehículos). */
static void validar_cuenta(void)
{
    Usuario lista[MAX_REGISTROS];
    char texto[TAM_MENSAJE];
    int total = leer_usuarios(lista);
    if (total < 0) { responder(0, "No se pudo leer el archivo de usuarios"); return; }
    int i = buscar_cuenta_pendiente(lista, total, memoria->token);
    if (i < 0) { responder(0, "No hay ninguna cuenta pendiente con ese token"); return; }

    if (memoria->aprobar != APROBAR_CUENTA && memoria->aprobar != RECHAZAR_SOLO_CUENTA &&
        memoria->aprobar != RECHAZAR_CON_DATOS) {
        responder(0, "Decisión no válida");
        return;
    }
    if (memoria->aprobar == APROBAR_CUENTA) {
        Usuario activada = lista[i];
        activada.estado = CUENTA_ACTIVA;
        memset(activada.token, 0, sizeof(activada.token));
        if (reemplazar_usuario(lista[i].nombre, &activada) != 0) { responder(0, "No se pudo activar la cuenta"); return; }
        snprintf(texto, sizeof(texto), "Datos validados y cuenta \"%s\" activada. Ya puede iniciar sesión.", lista[i].nombre);
    } else {
        if (eliminar_usuario(lista[i].nombre) != 0) { responder(0, "No se pudo eliminar la cuenta"); return; }
        if (memoria->aprobar == RECHAZAR_CON_DATOS && propietario_sin_vehiculos(lista[i].id_propietario) &&
            eliminar_propietario(lista[i].id_propietario) == 0)
            snprintf(texto, sizeof(texto), "Solicitud rechazada: se eliminaron la cuenta \"%s\" y sus datos.", lista[i].nombre);
        else
            snprintf(texto, sizeof(texto), "Solicitud rechazada: la cuenta \"%s\" se eliminó; los datos se conservan.", lista[i].nombre);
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
    if (!llenar_datos_de_apoyo(0)) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
    responder(1, "");
}

/* Cualquier usuario cambia SU contraseña; el administrador también su nombre. */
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

    /* Nombre vacío = conservar el actual. Un usuario normal no puede cambiarlo:
     * su cuenta se llama como su boleta. */
    if (sesion.rol == ROL_USUARIO && memoria->usuario_nuevo.nombre[0] &&
        strcasecmp(memoria->usuario_nuevo.nombre, sesion.usuario) != 0) {
        responder(0, "Tu cuenta usa tu boleta para iniciar sesión; solo puedes cambiar la contraseña");
        return;
    }
    snprintf(nuevo_nombre, sizeof(nuevo_nombre), "%s",
             memoria->usuario_nuevo.nombre[0] ? memoria->usuario_nuevo.nombre : sesion.usuario);
    if (sesion.rol == ROL_ADMIN && !nombre_usuario_valido(nuevo_nombre)) {
        responder(0, error_en_nombre_usuario(nuevo_nombre));
        return;
    }
    int repetido = buscar_usuario_sin_mayusculas(lista, total, nuevo_nombre);
    if (repetido >= 0 && repetido != yo) { responder(0, "Ese nombre de usuario ya está ocupado"); return; }

    Usuario cambiado = lista[yo];
    snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", nuevo_nombre);
    if (clave[0] != '\0') {   /* Contraseña vacía = conservar la actual */
        if (!contrasena_cumple_requisitos(clave)) { responder(0, error_en_contrasena(clave)); return; }
        if (generar_hash_clave(clave, cambiado.clave_hash) != 0) {
            responder(0, "No se pudo proteger la contraseña nueva; inténtalo otra vez");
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

/* Admin: cambia rol, propietario (o nombre, si es administrador) y/o
 * contraseña de cualquier cuenta. */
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
    int objetivo = buscar_usuario_sin_mayusculas(lista, total, memoria->usuario_objetivo);
    if (objetivo < 0) { responder(0, "No existe esa cuenta"); return; }
    Usuario cambiado = lista[objetivo];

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

    /* Nombre y propietario:
     *   - Administrador: nombre libre (vacío = conservar), sin propietario.
     *   - Usuario: el nombre es la boleta de su propietario, que no puede
     *     tener otra cuenta. */
    if (nuevo_rol == ROL_ADMIN) {
        cambiado.id_propietario = 0;
        if (nuevo_nombre[0] != '\0') {
            if (!nombre_usuario_valido(nuevo_nombre)) { responder(0, error_en_nombre_usuario(nuevo_nombre)); return; }
            snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", nuevo_nombre);
        }
    } else {
        Propietario propietarios[MAX_REGISTROS];
        int num_propietarios = leer_propietarios(propietarios);
        if (num_propietarios < 0) { responder(0, "No se pudo leer el archivo de propietarios"); return; }
        int dueno = buscar_propietario_por_id(propietarios, num_propietarios, memoria->usuario_nuevo.id_propietario);
        if (dueno < 0) { responder(0, "Ese ID no corresponde a un propietario registrado"); return; }
        int otra = buscar_cuenta_de_propietario(lista, total, propietarios[dueno].id);
        if (otra >= 0 && otra != objetivo) {
            char texto[TAM_MENSAJE];
            snprintf(texto, sizeof(texto), "Ese propietario ya tiene la cuenta \"%s\"", lista[otra].nombre);
            responder(0, texto);
            return;
        }
        cambiado.id_propietario = propietarios[dueno].id;
        snprintf(cambiado.nombre, sizeof(cambiado.nombre), "%s", propietarios[dueno].identificador);
    }
    if (nombre_ocupado_por_otra(lista, total, cambiado.nombre, objetivo)) {
        responder(0, "Ese nombre de usuario ya está ocupado");
        return;
    }

    /* Contraseña (vacía = conservar) */
    if (clave[0] != '\0') {
        if (!contrasena_cumple_requisitos(clave)) { responder(0, error_en_contrasena(clave)); return; }
        if (generar_hash_clave(clave, cambiado.clave_hash) != 0) {
            responder(0, "No se pudo proteger la contraseña nueva; inténtalo otra vez");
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
    int objetivo = buscar_usuario_sin_mayusculas(lista, total, memoria->usuario_objetivo);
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

/* Posición de la cuenta de USUARIO ligada a ese propietario, o -1. */
static int buscar_cuenta_de_propietario(const Usuario lista[], int total, int id_propietario)
{
    for (int i = 0; i < total; i++)
        if (lista[i].rol == ROL_USUARIO && lista[i].id_propietario == id_propietario) return i;
    return -1;
}

/* 1 si otra cuenta (distinta de la posición "excepto") ya usa ese nombre,
 * sin importar mayúsculas. */
static int nombre_ocupado_por_otra(const Usuario lista[], int total, const char *nombre, int excepto)
{
    for (int i = 0; i < total; i++)
        if (i != excepto && strcasecmp(lista[i].nombre, nombre) == 0) return 1;
    return 0;
}

static int contar_administradores(const Usuario lista[], int total)
{
    int cuantos = 0;
    for (int i = 0; i < total; i++) if (lista[i].rol == ROL_ADMIN) cuantos++;
    return cuantos;
}

/* Datos de apoyo para que el cliente muestre nombres en lugar de números:
 * copia seguidos los propietarios (y los vehículos si con_vehiculos es 1)
 * que esta sesión puede ver. La lista termina en el primer registro con id 0.
 * No toca memoria->total. Devuelve 0 si no se pudieron leer los archivos. */
static int llenar_datos_de_apoyo(int con_vehiculos)
{
    Propietario propietarios[MAX_REGISTROS];
    int num_propietarios = leer_propietarios(propietarios);
    if (num_propietarios < 0) return 0;
    memset(memoria->propietarios, 0, sizeof(memoria->propietarios));
    int n = 0;
    for (int i = 0; i < num_propietarios; i++)
        if (sesion.rol == ROL_ADMIN || propietarios[i].id == sesion.id_propietario)
            memoria->propietarios[n++] = propietarios[i];
    if (con_vehiculos) {
        Vehiculo vehiculos[MAX_REGISTROS];
        int num_vehiculos = leer_vehiculos(vehiculos);
        if (num_vehiculos < 0) return 0;
        memset(memoria->vehiculos, 0, sizeof(memoria->vehiculos));
        n = 0;
        for (int i = 0; i < num_vehiculos; i++)
            if (sesion.rol == ROL_ADMIN || vehiculos[i].id_propietario == sesion.id_propietario)
                memoria->vehiculos[n++] = vehiculos[i];
    }
    return 1;
}

/* 1 si el propietario tiene una cuenta que el admin todavía no valida. */
static int propietario_pendiente(int id_propietario)
{
    Usuario cuentas[MAX_REGISTROS];
    int total = leer_usuarios(cuentas);
    int i = total > 0 ? buscar_cuenta_de_propietario(cuentas, total, id_propietario) : -1;
    return i >= 0 && cuentas[i].estado == CUENTA_PENDIENTE;
}

/* 1 si ningún vehículo pertenece a ese propietario. */
static int propietario_sin_vehiculos(int id_propietario)
{
    Vehiculo vehiculos[MAX_REGISTROS];
    int total = leer_vehiculos(vehiculos);
    if (total < 0) return 0;
    for (int i = 0; i < total; i++)
        if (vehiculos[i].id_propietario == id_propietario) return 0;
    return 1;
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
