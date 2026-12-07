/*
 * cliente.c
 * ---------
 * Cliente del Sistema de Control Vehicular (interfaz de texto con ncurses).
 *
 * Qué hace:
 *   - Se conecta al servidor (memoria.c).
 *   - Muestra menús según el rol: sin sesión, usuario o administrador.
 *   - Cada acción llena la memoria compartida, pide la operación al
 *     servidor con solicitar() y muestra la respuesta.
 *
 * Teclas en todo el programa:
 *   Flechas / números: elegir    ENTER: aceptar    ESC: regresar
 *
 * Contenido (en este orden):
 *   1. Constantes y variables globales
 *   2. Prototipos
 *   3. main
 *   4. Menús
 *   5. Sesión y creación de cuentas
 *   6. Propietarios
 *   7. Vehículos
 *   8. Control de acceso (entradas y salidas)
 *   9. Mi perfil
 *  10. Gestión de cuentas (administrador)
 *  11. Comunicación con el servidor
 *  12. Interfaz: pantallas, teclado y formularios
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <ncurses.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include "memoria.h"

/* ===================== 1. Constantes y variables globales ===================== */

/* Colores (init_pair en main) */
#define COLOR_SELECCION 1
#define COLOR_EXITO     2
#define COLOR_ERROR     3
#define COLOR_TITULO    4
#define COLOR_MARCO     5

#define TECLA_ESC       27
#define TECLA_CTRL_U    21
#define ANCHO_FILA      1024     /* Bytes por fila en las tablas (UTF-8, terminales anchas) */
#define MAX_COLUMNAS    8        /* Columnas máximas de una tabla */
#define TAM_CELDA       128      /* Bytes por celda */
#define ESPERA_TECLA_MS 500      /* Cada cuánto se revisa si el servidor sigue vivo */
#define ESPERA_RESPUESTA_S 15    /* Segundos máximos esperando al servidor */
#define MIN_COLUMNAS    80       /* Tamaño mínimo de la terminal */
#define MIN_FILAS       24
#define RESPALDO_FILAS  300      /* Copia de la pantalla para redibujar al cambiar el tamaño */
#define RESPALDO_COLUMNAS 1000
#define FILA_DESDE_ABAJO(n) (-(n))   /* elegir_opcion: fila contada desde abajo (se recalcula) */

#define MENSAJE_SIN_CONEXION "Se perdió la conexión con el servidor. Cierra el cliente y vuelve a abrirlo."

static int rol_actual = ROL_SIN_SESION;
static int conexion_activa = 1;                  /* 0 cuando el servidor deja de responder */
static int aviso_sin_conexion_visto = 0;         /* 1 cuando ya se mostró "Se perdió la conexión" */
static char usuario_actual[TAM_USUARIO];
static volatile sig_atomic_t salida_pedida = 0;  /* 1 al presionar Ctrl+C */
static int sesion_expulsada = 0;                 /* 1 si el admin eliminó o cambió la cuenta en uso */

/* Cambio de tamaño de la ventana: antes de esperar cada tecla se guarda una
 * copia de la pantalla; si la ventana cambia, se restaura la parte de arriba y
 * cada función redibuja la suya (pie, mensajes, opciones) en su nuevo lugar. */
static WINDOW *respaldo = NULL;
static int filas_respaldo = 0, columnas_respaldo = 0;
static char titulo_actual[128];                  /* Para redibujar la barra al nuevo ancho */

/* Una columna de tabla: su título y el ancho mínimo al que se puede recortar. */
typedef struct {
    const char *titulo;
    int minimo;
} Columna;

/* Celdas de la tabla que se está armando (ver mostrar_tabla). */
static char celdas[MAX_REGISTROS][MAX_COLUMNAS][TAM_CELDA];

/* Un campo de un formulario: texto que se muestra, dónde se guarda y tamaño máximo. */
typedef struct {
    const char *etiqueta;
    char *valor;
    int maximo;
} CampoFormulario;

/* ===================== 2. Prototipos ===================== */

/* 3. Inicio */
static void iniciar_pantalla(void);
static void pedir_salida(int senal);

/* 4. Menús */
static void menu_bienvenida(void);
static void panel_administrador(void);
static void panel_usuario(void);
static void menu_propietarios(void);
static void menu_vehiculos(void);
static void menu_control_acceso(void);
static void menu_mi_perfil(void);
static void menu_gestion_cuentas(void);

/* 5. Sesión y cuentas */
static int  iniciar_sesion(void);
static void cerrar_sesion(void);
static void crear_cuenta(void);
static int  pedir_contrasena_nueva(int fila, char clave[TAM_CLAVE], int permitir_vacia);
static void mostrar_token(const char *cuenta, const char *token, int recien_creada);

/* 6. Propietarios */
static void ver_propietarios(void);
static void modificar_propietario(void);
static void eliminar_propietario(void);
static int  pedir_propietario_por_id(Propietario *encontrado);
static int  buscar_propietario_por_identificador(const char *identificador, Propietario *encontrado, char mensaje[TAM_MENSAJE]);

/* 7. Vehículos */
static void registrar_vehiculo(void);
static void ver_vehiculos(void);
static void modificar_vehiculo(void);
static int  capturar_datos_vehiculo(const char *titulo_formulario, Vehiculo *v, char *identificador_dueno);

/* 8. Control de acceso */
static void registrar_movimiento(int tipo);
static void ver_historial(void);
static void ver_vehiculos_dentro(void);

/* 9. Mi perfil */
static void ver_mi_perfil(void);
static void modificar_mis_datos(void);
static void modificar_mi_cuenta(void);
static int  obtener_mi_propietario(Propietario *p);

/* 10. Gestión de cuentas */
static void validar_cuenta_con_token(void);
static void ver_cuentas(void);
static void modificar_cuenta(void);
static void eliminar_cuenta(void);

/* 11. Comunicación con el servidor */
static int  solicitar(int operacion, char mensaje[TAM_MENSAJE]);
static int  esperar_respuesta(void);
static int  total_recibido(void);

/* 12. Interfaz */
static void titulo(const char *texto);
static void dibujar_encabezado(const char *texto);
static int  mostrar_resultado(int correcto, const char *texto);
static void mostrar_aviso(const char *texto);
static int  mostrar_mensaje(int correcto, int se_puede_corregir, const char *texto);
static int  dibujar_mensaje(int fila, int ultima_fila, const char *texto, int dibujar);
static int  confirmar(const char *pregunta);
static void pie(const char *largo, const char *corto);
static int  menu(const char *nombre, const char *opciones[], int n);
static int  elegir_opcion(int fila, const char *etiqueta, const char *opciones[], int n, int inicial);
static int  leer_texto(int fila, const char *etiqueta, char *destino, int maximo);
static int  leer_contrasena(int fila, const char *etiqueta, char *destino, int maximo);
static int  editar_linea(int fila, const char *etiqueta, char *destino, int maximo, int ocultar);
static int  capturar_formulario(const char *titulo_formulario, CampoFormulario campos[], int cantidad);
static int  mostrar_lista(const char *titulo_pantalla, const char *encabezado,
                          char filas[][ANCHO_FILA], int total, int inicio, const char *si_vacia);
static void agregar_celda(char *fila, size_t capacidad, const char *texto, int ancho);
static void mostrar_tabla(const char *titulo_pantalla, const Columna columnas[], int n_columnas,
                          int total, int empezar_al_final, const char *si_vacia);
static void celda(int fila, int columna, const char *texto);
static const Propietario *propietario_de_apoyo(int id);
static const Vehiculo *vehiculo_de_apoyo(int id);
static void nombre_de_propietario(int id, char *destino, size_t capacidad);
static int  ancho_en_pantalla(const char *texto);
static void agregar_caracter(char *destino, int maximo, wint_t caracter);
static void borrar_ultimo_caracter(char *texto);
static int  leer_tecla(wint_t *codigo, int vigilar_servidor, int fila_banda);
static int  es_cambio_de_tamano(int especial, wint_t codigo);
static int  pantalla_muy_chica(void);
static void esperar_tamano_minimo(void);
static void guardar_pantalla(void);
static void restaurar_pantalla(int fila_banda);
static int  es_enter(int especial, wint_t codigo);
static int  es_escape(int especial, wint_t codigo);
static int  es_borrar(int especial, wint_t codigo);

/* ===================== 3. main ===================== */

int main(void)
{
    if (setlocale(LC_ALL, "") == NULL || MB_CUR_MAX == 1)
        setlocale(LC_ALL, "C.UTF-8");

    if (cliente_conectar() == -1) {
        if (errno == ENOSPC)
            printf("El servidor ya tiene el máximo de %d clientes conectados. Intenta más tarde.\n", MAX_CLIENTES);
        else
            printf("No se pudo conectar con el servidor. Primero ejecuta ./servidor en otra terminal.\n");
        return 1;
    }

    signal(SIGINT, pedir_salida);    /* Ctrl+C */
    signal(SIGTERM, pedir_salida);   /* kill */
    signal(SIGHUP, pedir_salida);    /* Se cerró la ventana: igual se desconecta y limpia */
    signal(SIGPIPE, SIG_IGN);
    iniciar_pantalla();
    menu_bienvenida();

    if (respaldo) delwin(respaldo);
    endwin();
    cliente_desconectar();
    printf("Hasta luego.\n");
    return 0;
}

static void iniciar_pantalla(void)
{
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    set_escdelay(25);              /* Sin esto, ESC tarda 1 segundo en responder */
    timeout(ESPERA_TECLA_MS);      /* getch no se bloquea para siempre (ver leer_tecla) */
    curs_set(0);
    start_color();
    init_pair(COLOR_SELECCION, COLOR_WHITE, COLOR_MAGENTA);
    init_pair(COLOR_EXITO, COLOR_GREEN, COLOR_BLACK);
    init_pair(COLOR_ERROR, COLOR_RED, COLOR_BLACK);
    init_pair(COLOR_TITULO, COLOR_CYAN, COLOR_BLACK);
    init_pair(COLOR_MARCO, COLOR_BLUE, COLOR_BLACK);
    respaldo = newpad(RESPALDO_FILAS, RESPALDO_COLUMNAS);
    esperar_tamano_minimo();       /* Si la terminal es chica, pedir que la agranden */
}

/* Ctrl+C: solo marca la bandera; los menús se cierran solos y main limpia. */
static void pedir_salida(int senal)
{
    (void)senal;
    salida_pedida = 1;
}

/* ===================== 4. Menús ===================== */

static void menu_bienvenida(void)
{
    const char *opciones[] = { "Iniciar sesión", "Crear cuenta (registra tus datos)", "Salir" };
    while (conexion_activa && !salida_pedida) {
        int opcion = menu("Bienvenido", opciones, 3);
        if (opcion == 0) {
            if (!iniciar_sesion()) continue;
            if (rol_actual == ROL_ADMIN) panel_administrador();
            else panel_usuario();
            if (conexion_activa) cerrar_sesion();
            if (sesion_expulsada && conexion_activa && !salida_pedida) {
                sesion_expulsada = 0;
                titulo("Sesión cerrada");
                mostrar_aviso("El administrador eliminó o cambió tu cuenta. Se cerró tu sesión.");
            }
            sesion_expulsada = 0;
        } else if (opcion == 1) {
            crear_cuenta();
        } else if (!conexion_activa || salida_pedida || confirmar("¿Salir del programa?")) {
            break;
        }
    }
    /* Si la caída se notó fuera de un menú (por ejemplo, viendo una tabla),
     * todas las pantallas regresan hasta aquí sin avisar: se avisa ahora. */
    if (!conexion_activa && !salida_pedida && !aviso_sin_conexion_visto) {
        titulo("Sin conexión");
        mostrar_resultado(0, MENSAJE_SIN_CONEXION);
    }
}

static void panel_administrador(void)
{
    const char *opciones[] = { "Propietarios", "Vehículos", "Control de acceso (entradas y salidas)",
                               "Gestión de cuentas", "Mi perfil", "Cerrar sesión" };
    /* El nombre de la sesión ya aparece en la barra de arriba (titulo) */
    while (conexion_activa && !salida_pedida) {
        if (sesion_expulsada) return;
        switch (menu("Panel de ADMINISTRADOR", opciones, 6)) {
        case 0: menu_propietarios(); break;
        case 1: menu_vehiculos(); break;
        case 2: menu_control_acceso(); break;
        case 3: menu_gestion_cuentas(); break;
        case 4: menu_mi_perfil(); break;
        default:
            if (!conexion_activa || salida_pedida || sesion_expulsada || confirmar("¿Cerrar sesión?")) return;
        }
    }
}

static void panel_usuario(void)
{
    const char *opciones[] = { "Mis vehículos", "Mi perfil", "Cerrar sesión" };
    while (conexion_activa && !salida_pedida) {
        if (sesion_expulsada) return;
        switch (menu("Panel de USUARIO", opciones, 3)) {
        case 0: ver_vehiculos(); break;
        case 1: menu_mi_perfil(); break;
        default:
            if (!conexion_activa || salida_pedida || sesion_expulsada || confirmar("¿Cerrar sesión?")) return;
        }
    }
}

static void menu_propietarios(void)
{
    /* Cada persona registra sus datos al crear su cuenta; el admin los valida,
     * los consulta y los corrige. */
    const char *opciones[] = { "Ver propietarios", "Modificar propietario", "Eliminar propietario", "Regresar" };
    int opcion;
    while ((opcion = menu("Propietarios", opciones, 4)) != 3) {
        if (opcion == 0) ver_propietarios();
        else if (opcion == 1) modificar_propietario();
        else eliminar_propietario();
    }
}

static void menu_vehiculos(void)
{
    const char *opciones[] = { "Registrar vehículo", "Ver vehículos", "Modificar vehículo", "Regresar" };
    int opcion;
    while ((opcion = menu("Vehículos", opciones, 4)) != 3) {
        if (opcion == 0) registrar_vehiculo();
        else if (opcion == 1) ver_vehiculos();
        else modificar_vehiculo();
    }
}

static void menu_control_acceso(void)
{
    const char *opciones[] = { "Registrar entrada", "Registrar salida", "Vehículos dentro ahora",
                               "Ver historial", "Regresar" };
    int opcion;
    while ((opcion = menu("Control de acceso", opciones, 5)) != 4) {
        if (opcion == 0) registrar_movimiento(MOVIMIENTO_ENTRADA);
        else if (opcion == 1) registrar_movimiento(MOVIMIENTO_SALIDA);
        else if (opcion == 2) ver_vehiculos_dentro();
        else ver_historial();
    }
}

static void menu_mi_perfil(void)
{
    if (rol_actual == ROL_USUARIO) {
        const char *opciones[] = { "Ver mi información", "Modificar mis datos personales",
                                   "Cambiar contraseña", "Regresar" };
        int opcion;
        while ((opcion = menu("Mi perfil", opciones, 4)) != 3) {
            if (opcion == 0) ver_mi_perfil();
            else if (opcion == 1) modificar_mis_datos();
            else modificar_mi_cuenta();
        }
    } else {
        const char *opciones[] = { "Ver mi información", "Cambiar usuario o contraseña", "Regresar" };
        int opcion;
        while ((opcion = menu("Mi perfil", opciones, 3)) != 2) {
            if (opcion == 0) ver_mi_perfil();
            else modificar_mi_cuenta();
        }
    }
}

static void menu_gestion_cuentas(void)
{
    const char *opciones[] = { "Validar cuenta con token", "Ver cuentas",
                               "Modificar cuenta", "Eliminar cuenta", "Regresar" };
    int opcion;
    while ((opcion = menu("Gestión de cuentas", opciones, 5)) != 4) {
        if (opcion == 0) validar_cuenta_con_token();
        else if (opcion == 1) ver_cuentas();
        else if (opcion == 2) modificar_cuenta();
        else eliminar_cuenta();
    }
}

/* ===================== 5. Sesión y creación de cuentas ===================== */

/* Devuelve 1 si la sesión se inició. */
static int iniciar_sesion(void)
{
    char usuario[TAM_USUARIO] = {0}, contrasena[TAM_CLAVE] = {0}, mensaje[TAM_MENSAJE];
    titulo("Iniciar sesión");
    mvprintw(5, 3, "Usuarios: escribe tu boleta / No. de empleado / INE.");
    mvprintw(6, 3, "Administradores: escribe tu nombre de usuario.");
    if (!leer_texto(8, "Boleta o usuario", usuario, (int)sizeof(usuario) - 1)) return 0;
    if (!leer_contrasena(10, "Contraseña", contrasena, (int)sizeof(contrasena) - 1)) return 0;

    /* Errores de formato: se dicen exactos sin preguntar al servidor */
    const char *error = error_en_inicio_sesion(usuario, contrasena);
    if (error != NULL) {
        memset(contrasena, 0, sizeof(contrasena));
        mostrar_resultado(0, error);
        return 0;
    }

    snprintf(memoria->usuario, sizeof(memoria->usuario), "%s", usuario);
    snprintf(memoria->contrasena, sizeof(memoria->contrasena), "%s", contrasena);
    memset(contrasena, 0, sizeof(contrasena));
    memset(memoria->token, 0, sizeof(memoria->token));
    int correcto = solicitar(INICIAR_SESION, mensaje);
    memset(memoria->contrasena, 0, sizeof(memoria->contrasena));

    rol_actual = correcto ? memoria->rol : ROL_SIN_SESION;
    if (correcto) snprintf(usuario_actual, sizeof(usuario_actual), "%s", memoria->usuario);
    else if (conexion_activa && memoria->token[0]) mostrar_token(memoria->usuario, memoria->token, 0);   /* Cuenta pendiente */
    else mostrar_resultado(0, mensaje);   /* Si entró, va directo al panel */
    return correcto;
}

static void cerrar_sesion(void)
{
    solicitar(CERRAR_SESION, NULL);
    rol_actual = ROL_SIN_SESION;
    usuario_actual[0] = '\0';
}

/* Sin sesión: la persona registra sus datos y crea su cuenta, que queda
 * pendiente hasta que el administrador la valida con el token. Si su boleta
 * ya estaba registrada (sin cuenta), solo crea su contraseña. */
static void crear_cuenta(void)
{
    Propietario p;
    char mensaje[TAM_MENSAJE], clave[TAM_CLAVE] = {0};
    memset(&p, 0, sizeof(p));

    /* Paso 1: tipo y boleta (con formato correcto y sin cuenta todavía) */
    int verificado = 0, ya_registrada = 0;
    while (!verificado && conexion_activa && !salida_pedida) {
        titulo("Crear cuenta  -  Paso 1 de 3: boleta");
        mvprintw(4, 3, "Con esta boleta iniciarás sesión. Cada persona tiene una sola cuenta.");
        int tipo = elegir_opcion(6, "Tipo de propietario", tipos_propietario, NUM_TIPOS_PROPIETARIO, p.tipo);
        if (tipo < 0) return;
        p.tipo = tipo;
        if (!leer_texto(8, "Boleta / No. de empleado / INE", p.identificador, TAM_IDENT - 1)) return;
        memset(&memoria->propietario, 0, sizeof(memoria->propietario));
        memoria->propietario.tipo = p.tipo;
        snprintf(memoria->propietario.identificador, sizeof(memoria->propietario.identificador), "%s", p.identificador);
        if (solicitar(VALIDAR_PROPIETARIO, mensaje)) {
            verificado = 1;
            ya_registrada = memoria->total == 1;
        } else if (mostrar_resultado(0, mensaje) || !conexion_activa) {
            return;
        }
    }
    if (!verificado) return;

    if (ya_registrada) {   /* Sus datos ya están: solo falta la contraseña */
        titulo("Crear cuenta  -  Paso 2 de 2: contraseña");
        mvprintw(4, 3, "Tu boleta ya está registrada: solo falta tu contraseña.");
        mvprintw(5, 3, "El administrador revisará tus datos con tu token.");
        if (!pedir_contrasena_nueva(6, clave, 0)) return;
        memset(&memoria->usuario_nuevo, 0, sizeof(memoria->usuario_nuevo));
        memoria->usuario_nuevo.rol = ROL_USUARIO;
        snprintf(memoria->contrasena_nueva, sizeof(memoria->contrasena_nueva), "%s", clave);
        memset(clave, 0, sizeof(clave));
        memoria->propietario = p;
        memset(memoria->token, 0, sizeof(memoria->token));
        if (solicitar(CREAR_USUARIO, mensaje)) mostrar_token(memoria->usuario_nuevo.nombre, memoria->token, 1);
        else mostrar_resultado(0, mensaje);
        return;
    }

    /* Paso 2: datos personales. Paso 3: contraseña. Si el servidor rechaza
     * algo, se regresa al paso 2 con los datos escritos. */
    CampoFormulario campos[] = {
        {"Nombre(s)",                       p.nombre,    TAM_NOMBRE - 1},
        {"Apellidos",                       p.apellidos, TAM_NOMBRE - 1},
        {"Teléfono, 10 dígitos (opcional)", p.telefono,  TAM_TELEFONO - 1},
        {"Correo (opcional)",               p.correo,    TAM_CORREO - 1},
        {"Escuela o área (opcional)",       p.escuela,   TAM_ESCUELA - 1}
    };
    int enviada = 0;
    while (!enviada && conexion_activa && !salida_pedida) {
        if (!capturar_formulario("Crear cuenta  -  Paso 2 de 3: tus datos", campos, 5)) return;
        const char *error = error_en_propietario(&p);
        if (error) {
            if (mostrar_resultado(0, error)) return;
            continue;
        }
        titulo("Crear cuenta  -  Paso 3 de 3: contraseña");
        if (!pedir_contrasena_nueva(5, clave, 0)) return;

        memset(&memoria->usuario_nuevo, 0, sizeof(memoria->usuario_nuevo));
        memoria->usuario_nuevo.rol = ROL_USUARIO;
        snprintf(memoria->contrasena_nueva, sizeof(memoria->contrasena_nueva), "%s", clave);
        memset(clave, 0, sizeof(clave));
        memoria->propietario = p;
        memset(memoria->token, 0, sizeof(memoria->token));

        if (solicitar(CREAR_USUARIO, mensaje)) enviada = 1;
        else if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }
    if (enviada) mostrar_token(memoria->usuario_nuevo.nombre, memoria->token, 1);
}

/* Pide contraseña + confirmación y revisa requisitos.
 * Si permitir_vacia es 1, dejarla vacía significa "no cambiarla".
 * Devuelve 1 si quedó lista (o vacía permitida), 0 si se canceló. */
static int pedir_contrasena_nueva(int fila, char clave[TAM_CLAVE], int permitir_vacia)
{
    char confirmar_clave[TAM_CLAVE];
    while (!salida_pedida) {   /* Termina al aceptar (return 1), con ESC o con Ctrl+C */
        memset(clave, 0, TAM_CLAVE);
        memset(confirmar_clave, 0, sizeof(confirmar_clave));
        mvprintw(fila, 3, "Requisitos: 8 o más caracteres, con mayúscula, minúscula,");
        mvprintw(fila + 1, 3, "número y símbolo (ejemplo: Auto2026!).%s",
                 permitir_vacia ? "  Vacía = no cambiarla." : "");
        if (!leer_contrasena(fila + 3, "Contraseña", clave, TAM_CLAVE - 1)) return 0;
        if (clave[0] == '\0' && permitir_vacia) return 1;
        if (!contrasena_cumple_requisitos(clave)) {
            if (mostrar_resultado(0, error_en_contrasena(clave))) break;
            continue;
        }
        if (!leer_contrasena(fila + 4, "Repite la contraseña", confirmar_clave, TAM_CLAVE - 1)) break;
        if (strcmp(clave, confirmar_clave) != 0) {
            if (mostrar_resultado(0, "Las contraseñas no coinciden. Escríbelas otra vez.")) break;
            move(fila + 4, 0);
            clrtoeol();
            continue;
        }
        memset(confirmar_clave, 0, sizeof(confirmar_clave));
        return 1;
    }
    memset(clave, 0, TAM_CLAVE);
    memset(confirmar_clave, 0, sizeof(confirmar_clave));
    return 0;
}

/* Pantalla con el token de una cuenta pendiente y qué hacer con él. */
static void mostrar_token(const char *cuenta, const char *token, int recien_creada)
{
    char visible[TAM_TOKEN_VISIBLE];
    formatear_token(token, visible);
    titulo(recien_creada ? "Solicitud registrada: falta la validación" : "Cuenta pendiente de validación");
    mvprintw(5, 3, "Cuenta (inicias sesión con): %s", cuenta);
    mvprintw(7, 3, "Tu token de activación es:");
    attron(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    mvprintw(9, 8, "%s", visible);
    attroff(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    mvprintw(11, 3, "Para activar tu cuenta:");
    mvprintw(12, 5, "1. Anota este token.");
    mvprintw(13, 5, "2. Llévalo al administrador con tu credencial (boleta, gafete o INE).");
    mvprintw(14, 5, "3. Él revisa que tus datos coincidan y activa la cuenta.");
    mvprintw(16, 3, "Si lo pierdes, intenta iniciar sesión y se mostrará de nuevo.");
    mostrar_resultado(1, "");
}

/* ===================== 6. Propietarios ===================== */

static void ver_propietarios(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_PROPIETARIOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    const Columna columnas[] = { {"ID", 2}, {"TIPO", 6}, {"IDENTIFICADOR", 8}, {"NOMBRE", 12},
                                 {"TELÉFONO", 6}, {"CORREO", 8} };
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Propietario *p = &memoria->propietarios[i];
        char id[12], nombre[2 * TAM_NOMBRE];
        snprintf(id, sizeof(id), "%d", p->id);
        snprintf(nombre, sizeof(nombre), "%s %s", p->nombre, p->apellidos);
        celda(i, 0, id);
        celda(i, 1, nombre_tipo_propietario(p->tipo));
        celda(i, 2, p->identificador);
        celda(i, 3, nombre);
        celda(i, 4, p->telefono[0] ? p->telefono : "-");
        celda(i, 5, p->correo[0] ? p->correo : "-");
    }
    mostrar_tabla("Propietarios registrados", columnas, 6, total, 0, "No hay propietarios registrados.");
}

static void modificar_propietario(void)
{
    Propietario p;
    char mensaje[TAM_MENSAJE];
    titulo("Modificar propietario");
    if (!pedir_propietario_por_id(&p)) return;

    titulo("Modificar propietario");
    mvprintw(4, 3, "Propietario: %s %s", p.nombre, p.apellidos);
    int tipo = elegir_opcion(6, "Tipo (ENTER conserva el actual)", tipos_propietario, NUM_TIPOS_PROPIETARIO, p.tipo);
    if (tipo < 0) return;
    p.tipo = tipo;

    CampoFormulario campos[] = {
        {"Boleta / No. de empleado / INE", p.identificador, TAM_IDENT - 1},
        {"Nombre(s)",                      p.nombre,        TAM_NOMBRE - 1},
        {"Apellidos",                      p.apellidos,     TAM_NOMBRE - 1},
        {"Teléfono, 10 dígitos (opcional)", p.telefono,     TAM_TELEFONO - 1},
        {"Correo (opcional)",              p.correo,        TAM_CORREO - 1},
        {"Escuela o área (opcional)",      p.escuela,       TAM_ESCUELA - 1}
    };
    while (conexion_activa && !salida_pedida) {
        if (!capturar_formulario("Modificar propietario - datos", campos, 6)) return;
        const char *error = error_en_propietario(&p);
        if (error) {
            if (mostrar_resultado(0, error)) return;
            continue;
        }
        memoria->propietario = p;
        int correcto = solicitar(MODIFICAR_PROPIETARIO, mensaje);
        if (mostrar_resultado(correcto, mensaje) || correcto || !conexion_activa) return;
    }
}

/* Borra a un propietario junto con su cuenta y sus vehículos. */
static void eliminar_propietario(void)
{
    Propietario p;
    char mensaje[TAM_MENSAJE], pregunta[TAM_IDENT + 2 * TAM_NOMBRE + 64];
    titulo("Eliminar propietario");
    if (!pedir_propietario_por_id(&p)) return;
    titulo("Eliminar propietario");
    mvprintw(5, 3, "Propietario:   %s %s", p.nombre, p.apellidos);
    mvprintw(6, 3, "Identificador: %s", p.identificador);
    attron(A_BOLD);
    mvprintw(8, 3, "También se borran su cuenta y sus vehículos.");
    mvprintw(9, 3, "El historial de entradas y salidas se conserva.");
    attroff(A_BOLD);
    snprintf(pregunta, sizeof(pregunta), "¿Eliminar a %s %s (%s)?", p.nombre, p.apellidos, p.identificador);
    if (!confirmar(pregunta)) return;
    memset(&memoria->propietario, 0, sizeof(memoria->propietario));
    memoria->propietario.id = p.id;
    int correcto = solicitar(ELIMINAR_PROPIETARIO, mensaje);
    mostrar_resultado(correcto, mensaje);
}

/* Pide el ID de un propietario y lo busca en la lista. 1 = encontrado. */
static int pedir_propietario_por_id(Propietario *encontrado)
{
    char entrada[12] = {0}, mensaje[TAM_MENSAJE];
    int id;
    if (!leer_texto(5, "ID del propietario (columna ID en \"Ver propietarios\")", entrada, (int)sizeof(entrada) - 1))
        return 0;
    if (!convertir_entero(entrada, &id) || id < 1) {
        char texto[96];
        snprintf(texto, sizeof(texto), "ID: \"%s\" no es un ID válido; escribe solo el número, por ejemplo 3.", entrada);
        mostrar_resultado(0, texto);
        return 0;
    }

    if (!solicitar(LISTA_PROPIETARIOS, mensaje)) { mostrar_resultado(0, mensaje); return 0; }
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        if (memoria->propietarios[i].id == id) {
            *encontrado = memoria->propietarios[i];
            return 1;
        }
    }
    char texto[96];
    snprintf(texto, sizeof(texto), "No existe un propietario con el ID %d. Revisa la columna ID en \"Ver propietarios\".", id);
    mostrar_resultado(0, texto);
    return 0;
}

/* Pregunta al servidor por un propietario usando su boleta / No. empleado / INE. */
static int buscar_propietario_por_identificador(const char *identificador, Propietario *encontrado,
                                                char mensaje[TAM_MENSAJE])
{
    memset(&memoria->propietario, 0, sizeof(memoria->propietario));
    snprintf(memoria->propietario.identificador, sizeof(memoria->propietario.identificador), "%s", identificador);
    if (!solicitar(BUSCAR_PROPIETARIO, mensaje)) return 0;
    *encontrado = memoria->propietarios[0];
    return 1;
}

/* ===================== 7. Vehículos ===================== */

static void registrar_vehiculo(void)
{
    Vehiculo v;
    Propietario dueno;
    char identificador[TAM_IDENT] = {0}, mensaje[TAM_MENSAJE];
    memset(&v, 0, sizeof(v));

    /* Paso 1: encontrar al dueño */
    int encontrado = 0;
    while (!encontrado && conexion_activa && !salida_pedida) {
        titulo("Registrar vehículo  -  dueño");
        if (!leer_texto(5, "Boleta / No. de empleado / INE del dueño", identificador, TAM_IDENT - 1)) return;
        const char *error = error_en_boleta(-1, identificador);
        if (error) {
            if (mostrar_resultado(0, error)) return;
            continue;
        }
        if (buscar_propietario_por_identificador(identificador, &dueno, mensaje)) {
            encontrado = 1;
        } else {
            char texto[TAM_IDENT + 96];
            snprintf(texto, sizeof(texto), "No hay ningún propietario con la boleta / INE %s. La persona debe registrarse en \"Crear cuenta\".", identificador);
            if (mostrar_resultado(0, texto) || !conexion_activa) return;
        }
    }
    if (!encontrado) return;
    v.id_propietario = dueno.id;

    /* Paso 2: tipo */
    titulo("Registrar vehículo  -  tipo");
    mvprintw(4, 3, "Dueño: %s %s", dueno.nombre, dueno.apellidos);
    v.tipo = elegir_opcion(6, "Tipo de vehículo", tipos_vehiculo, NUM_TIPOS_VEHICULO, 0);
    if (v.tipo < 0) return;

    /* Paso 3: datos */
    if (capturar_datos_vehiculo("Registrar vehículo - datos", &v, NULL))
        mostrar_resultado(1, memoria->mensaje);
}

static void ver_vehiculos(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_VEHICULOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    /* El usuario solo ve sus vehículos: la columna DUEÑO sobra */
    const Columna columnas[] = { {"ID", 2}, {"PLACA", 8}, {"TIPO", 6}, {"MARCA", 6}, {"MODELO", 6},
                                 {"AÑO", 4}, {"COLOR", 5}, {"DUEÑO", 10} };
    int n_columnas = rol_actual == ROL_ADMIN ? 8 : 7;
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Vehiculo *v = &memoria->vehiculos[i];
        char id[12], anio[12] = "-", dueno[2 * TAM_NOMBRE];
        snprintf(id, sizeof(id), "%d", v->id);
        if (v->anio > 0) snprintf(anio, sizeof(anio), "%d", v->anio);
        nombre_de_propietario(v->id_propietario, dueno, sizeof(dueno));
        celda(i, 0, id);
        celda(i, 1, v->placa);
        celda(i, 2, nombre_tipo_vehiculo(v->tipo));
        celda(i, 3, v->marca);
        celda(i, 4, v->modelo[0] ? v->modelo : "-");
        celda(i, 5, anio);
        celda(i, 6, v->color[0] ? v->color : "-");
        celda(i, 7, dueno);
    }
    mostrar_tabla(rol_actual == ROL_ADMIN ? "Vehículos registrados" : "Mis vehículos",
                  columnas, n_columnas, total, 0, "No hay vehículos registrados.");
}

static void modificar_vehiculo(void)
{
    Vehiculo v;
    char entrada[12] = {0}, mensaje[TAM_MENSAJE], identificador[TAM_IDENT] = {0};
    int id, encontrado = 0;

    titulo("Modificar vehículo");
    if (!leer_texto(5, "ID del vehículo (columna ID en \"Ver vehículos\")", entrada, (int)sizeof(entrada) - 1)) return;
    if (!convertir_entero(entrada, &id) || id < 1) {
        char texto[96];
        snprintf(texto, sizeof(texto), "ID: \"%s\" no es un ID válido; escribe solo el número, por ejemplo 3.", entrada);
        mostrar_resultado(0, texto);
        return;
    }

    /* Buscar el vehículo y el identificador de su dueño (la lista trae ambos) */
    if (!solicitar(LISTA_VEHICULOS, mensaje)) { mostrar_resultado(0, mensaje); return; }
    int total = total_recibido();
    for (int i = 0; i < total && !encontrado; i++) {
        if (memoria->vehiculos[i].id == id) { v = memoria->vehiculos[i]; encontrado = 1; }
    }
    if (!encontrado) {
        char texto[96];
        snprintf(texto, sizeof(texto), "No existe un vehículo con el ID %d. Revisa la columna ID en \"Ver vehículos\".", id);
        mostrar_resultado(0, texto);
        return;
    }
    const Propietario *dueno_actual = propietario_de_apoyo(v.id_propietario);
    if (dueno_actual) snprintf(identificador, sizeof(identificador), "%s", dueno_actual->identificador);

    titulo("Modificar vehículo");
    mvprintw(4, 3, "Vehículo: %s %s (%s)", v.marca, v.modelo, v.placa);
    int tipo = elegir_opcion(6, "Tipo (ENTER conserva el actual)", tipos_vehiculo, NUM_TIPOS_VEHICULO, v.tipo);
    if (tipo < 0) return;
    v.tipo = tipo;

    if (!capturar_datos_vehiculo("Modificar vehículo - datos", &v, identificador)) return;
    mostrar_resultado(1, memoria->mensaje);
}

/*
 * Formulario de datos del vehículo (alta y modificación).
 * Si identificador_dueno no es NULL, también permite cambiar al dueño.
 * Envía ALTA_VEHICULO o MODIFICAR_VEHICULO según v->id (0 = nuevo).
 * Devuelve 1 si el servidor aceptó; el mensaje queda en memoria->mensaje.
 */
static int capturar_datos_vehiculo(const char *titulo_formulario, Vehiculo *v, char *identificador_dueno)
{
    char anio[5] = {0}, mensaje[TAM_MENSAJE];
    if (v->anio >= ANIO_MINIMO && v->anio <= ANIO_MAXIMO) snprintf(anio, sizeof(anio), "%d", v->anio);

    CampoFormulario campos[] = {
        {requiere_placa(v->tipo) ? "Placa" : "Placa (vacía si no tiene)", v->placa, TAM_PLACA - 1},
        {"Marca",                     v->marca,  TAM_MARCA - 1},
        {"Modelo (opcional)",         v->modelo, TAM_MODELO - 1},
        {"Año, ej. 2020 (opcional)",  anio,      4},
        {"Color (opcional)",          v->color,  TAM_COLOR - 1},
        {"Boleta / No. empleado / INE del dueño", identificador_dueno, TAM_IDENT - 1}
    };
    int cantidad = identificador_dueno ? 6 : 5;

    while (conexion_activa && !salida_pedida) {
        if (!capturar_formulario(titulo_formulario, campos, cantidad)) return 0;

        /* Revisar año y demás datos antes de molestar al servidor */
        v->anio = 0;
        if (anio[0] && !convertir_entero(anio, &v->anio)) {
            char texto[96];
            snprintf(texto, sizeof(texto), "Corrige este dato:\n- Año: \"%s\" no es un número; escribe por ejemplo 2020, o déjalo vacío.", anio);
            if (mostrar_resultado(0, texto)) return 0;
            continue;
        }
        const char *error = error_en_vehiculo(v);
        if (error) {
            if (mostrar_resultado(0, error)) return 0;
            continue;
        }
        if (identificador_dueno) {   /* Si se cambió el dueño, obtener su ID */
            Propietario dueno;
            if (!buscar_propietario_por_identificador(identificador_dueno, &dueno, mensaje)) {
                char texto[TAM_IDENT + 64];
                snprintf(texto, sizeof(texto), "No hay ningún propietario con la boleta / INE %s.", identificador_dueno);
                if (mostrar_resultado(0, texto) || !conexion_activa) return 0;
                continue;
            }
            v->id_propietario = dueno.id;
        }

        memoria->vehiculo = *v;
        if (solicitar(v->id == 0 ? ALTA_VEHICULO : MODIFICAR_VEHICULO, mensaje)) return 1;
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return 0;
    }
    return 0;   /* Ctrl+C o conexión perdida */
}

/* ===================== 8. Control de acceso ===================== */

static void registrar_movimiento(int tipo)
{
    const char *nombre = tipo == MOVIMIENTO_ENTRADA ? "Registrar ENTRADA" : "Registrar SALIDA";
    char entrada[TAM_PLACA] = {0}, mensaje[TAM_MENSAJE];

    while (conexion_activa && !salida_pedida) {   /* ENTER registra otro vehículo; ESC regresa */
        titulo(nombre);
        mvprintw(5, 3, "Escribe la placa (ej. ABC-1234) o el número de ID del vehículo.");
        if (!leer_texto(7, "Placa o ID", entrada, TAM_PLACA - 1)) return;

        Movimiento m;
        memset(&m, 0, sizeof(m));
        m.tipo = tipo;
        if (es_numero(entrada) && strlen(entrada) < 5) {
            /* Números cortos = ID (las placas tienen al menos 5 caracteres) */
            convertir_entero(entrada, &m.id_vehiculo);
        } else if (placa_valida(entrada)) {
            snprintf(m.placa, sizeof(m.placa), "%s", entrada);
        } else {
            char texto[TAM_PLACA + 128];
            if (entrada[0] == '\0')
                snprintf(texto, sizeof(texto), "Escribe la placa (ej. ABC-1234) o el número de ID del vehículo.");
            else
                snprintf(texto, sizeof(texto), "\"%s\" no es una placa (5 a 10 letras, números o guiones) ni un ID (número de hasta 4 cifras).", entrada);
            if (mostrar_resultado(0, texto)) return;
            continue;
        }
        memoria->movimiento = m;
        int correcto = solicitar(REGISTRAR_MOVIMIENTO, mensaje);
        if (correcto) {
            /* Listo para el siguiente vehículo: ENTER registra otro, ESC regresa */
            entrada[0] = '\0';
            if (mostrar_resultado(1, mensaje)) return;
            continue;
        }
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }
}

/* Historial completo, o solo el de las placas que contengan lo que se escriba. */
static void ver_historial(void)
{
    char mensaje[TAM_MENSAJE], filtro[TAM_PLACA] = {0};
    titulo("Ver historial");
    mvprintw(5, 3, "Escribe una placa (o parte de ella) para ver solo sus movimientos.");
    mvprintw(6, 3, "Déjalo vacío y presiona ENTER para ver todo el historial.");
    if (!leer_texto(8, "Placa", filtro, TAM_PLACA - 1)) return;
    convertir_mayusculas(filtro);
    /* El servidor filtra en todo el historial y manda los más recientes */
    memset(&memoria->movimiento, 0, sizeof(memoria->movimiento));
    snprintf(memoria->movimiento.placa, sizeof(memoria->movimiento.placa), "%s", filtro);
    if (!solicitar(LISTA_MOVIMIENTOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    const Columna columnas[] = { {"ID", 2}, {"MOVIMIENTO", 7}, {"PLACA", 8}, {"TIPO", 6},
                                 {"DUEÑO", 10}, {"FECHA Y HORA", 19}, {"REGISTRÓ", 6} };
    int total = total_recibido(), filas = 0;
    for (int i = 0; i < total; i++) {
        const Movimiento *m = &memoria->movimientos[i];
        const Vehiculo *v = vehiculo_de_apoyo(m->id_vehiculo);
        char id[12], dueno[2 * TAM_NOMBRE];
        snprintf(id, sizeof(id), "%d", m->id);
        nombre_de_propietario(v ? v->id_propietario : 0, dueno, sizeof(dueno));
        celda(filas, 0, id);
        celda(filas, 1, m->tipo == MOVIMIENTO_ENTRADA ? "Entrada" : "Salida");
        celda(filas, 2, m->placa);
        celda(filas, 3, v ? nombre_tipo_vehiculo(v->tipo) : "(eliminado)");
        celda(filas, 4, v ? dueno : "-");
        celda(filas, 5, m->fecha);
        celda(filas, 6, m->usuario);
        filas++;
    }
    char nombre[TAM_PLACA + 48 + TAM_MENSAJE], vacia[TAM_PLACA + 64];
    /* Si el historial es más grande de lo que cabe, el servidor manda en el
     * mensaje "N más recientes de M" */
    char parte[TAM_MENSAJE + 4] = "";
    if (mensaje[0]) snprintf(parte, sizeof(parte), " (%s)", mensaje);
    if (filtro[0]) {
        snprintf(nombre, sizeof(nombre), "Historial de las placas con \"%s\"%s", filtro, parte);
        snprintf(vacia, sizeof(vacia), "Ninguna placa con \"%s\" tiene movimientos.", filtro);
    } else {
        snprintf(nombre, sizeof(nombre), "Historial de entradas y salidas%s", parte);
        snprintf(vacia, sizeof(vacia), "Todavía no hay movimientos registrados.");
    }
    /* Empieza al final para ver primero lo más reciente */
    mostrar_tabla(nombre, columnas, 7, filas, 1, vacia);
}

/* Vehículos cuyo último movimiento fue una entrada, con la hora en que entraron.
 * El servidor los busca en todo el historial (LISTA_DENTRO). */
static void ver_vehiculos_dentro(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_DENTRO, mensaje)) { mostrar_resultado(0, mensaje); return; }

    const Columna columnas[] = { {"PLACA", 8}, {"TIPO", 6}, {"MARCA", 6}, {"COLOR", 5},
                                 {"DUEÑO", 10}, {"ENTRÓ", 19} };
    int total = total_recibido(), filas = 0;
    for (int i = 0; i < total; i++) {   /* Ya vienen ordenados por hora de entrada */
        const Movimiento *m = &memoria->movimientos[i];
        const Vehiculo *v = vehiculo_de_apoyo(m->id_vehiculo);
        char dueno[2 * TAM_NOMBRE];
        nombre_de_propietario(v ? v->id_propietario : 0, dueno, sizeof(dueno));
        celda(filas, 0, m->placa);
        celda(filas, 1, v ? nombre_tipo_vehiculo(v->tipo) : "(eliminado)");
        celda(filas, 2, v ? v->marca : "-");
        celda(filas, 3, v && v->color[0] ? v->color : "-");
        celda(filas, 4, v ? dueno : "-");
        celda(filas, 5, m->fecha);
        filas++;
    }
    char nombre[64];
    snprintf(nombre, sizeof(nombre), "Vehículos dentro ahora: %d", filas);
    mostrar_tabla(nombre, columnas, 6, filas, 0, "No hay ningún vehículo dentro del plantel.");
}

/* ===================== 9. Mi perfil ===================== */

static void ver_mi_perfil(void)
{
    Propietario p;
    int tiene_propietario = rol_actual == ROL_USUARIO && obtener_mi_propietario(&p);
    if (!conexion_activa) return;

    titulo("Mi información");
    mvprintw(5, 3, "Cuenta: %s", usuario_actual);
    mvprintw(6, 3, "Rol:    %s", rol_actual == ROL_ADMIN ? "Administrador" : "Usuario");
    if (tiene_propietario) {
        mvprintw(8, 3,  "Nombre:        %s %s", p.nombre, p.apellidos);
        mvprintw(9, 3,  "Tipo:          %s", nombre_tipo_propietario(p.tipo));
        mvprintw(10, 3, "Identificador: %s", p.identificador);
        mvprintw(11, 3, "Teléfono:      %s", p.telefono[0] ? p.telefono : "No registrado");
        mvprintw(12, 3, "Correo:        %s", p.correo[0] ? p.correo : "No registrado");
        mvprintw(13, 3, "Escuela/área:  %s", p.escuela[0] ? p.escuela : "No registrada");
    } else if (rol_actual == ROL_USUARIO) {
        mvprintw(8, 3, "No se encontró el propietario asociado a esta cuenta.");
    }
    mostrar_resultado(1, "");
}

static void modificar_mis_datos(void)
{
    Propietario p;
    char mensaje[TAM_MENSAJE];
    if (!obtener_mi_propietario(&p)) {
        if (conexion_activa) mostrar_resultado(0, "No se encontró el propietario asociado a tu cuenta");
        return;
    }
    CampoFormulario campos[] = {
        {"Nombre(s)",                       p.nombre,    TAM_NOMBRE - 1},
        {"Apellidos",                       p.apellidos, TAM_NOMBRE - 1},
        {"Teléfono, 10 dígitos (opcional)", p.telefono,  TAM_TELEFONO - 1},
        {"Correo (opcional)",               p.correo,    TAM_CORREO - 1},
        {"Escuela o área (opcional)",       p.escuela,   TAM_ESCUELA - 1}
    };
    while (conexion_activa && !salida_pedida) {
        if (!capturar_formulario("Modificar mis datos personales", campos, 5)) return;
        const char *error = error_en_propietario(&p);
        if (error) {
            if (mostrar_resultado(0, error)) return;
            continue;
        }
        memoria->propietario = p;
        int correcto = solicitar(ACTUALIZAR_DATOS_PERFIL, mensaje);
        if (mostrar_resultado(correcto, mensaje) || correcto || !conexion_activa) return;
    }
}

static void modificar_mi_cuenta(void)
{
    char nuevo_nombre[TAM_USUARIO] = {0}, clave[TAM_CLAVE] = {0}, mensaje[TAM_MENSAJE];
    int fila_clave = 7;
    if (rol_actual == ROL_ADMIN) {
        titulo("Cambiar usuario o contraseña");
        mvprintw(5, 3, "Usuario actual: %s   (deja un campo vacío para no cambiarlo)", usuario_actual);
        if (!leer_texto(7, "Nuevo usuario", nuevo_nombre, TAM_USUARIO - 1)) return;
        if (nuevo_nombre[0] && !nombre_usuario_valido(nuevo_nombre)) {
            mostrar_resultado(0, error_en_nombre_usuario(nuevo_nombre));
            return;
        }
        fila_clave = 9;
    } else {
        /* Un usuario inicia sesión con su boleta: solo cambia la contraseña */
        titulo("Cambiar contraseña");
        mvprintw(5, 3, "Inicias sesión con tu boleta: %s", usuario_actual);
    }
    if (!pedir_contrasena_nueva(fila_clave, clave, rol_actual == ROL_ADMIN)) return;
    if (!nuevo_nombre[0] && !clave[0]) { mostrar_resultado(0, "No cambiaste nada: los dos campos quedaron vacíos."); return; }

    memset(&memoria->usuario_nuevo, 0, sizeof(memoria->usuario_nuevo));
    snprintf(memoria->usuario_nuevo.nombre, sizeof(memoria->usuario_nuevo.nombre), "%s", nuevo_nombre);
    snprintf(memoria->contrasena_nueva, sizeof(memoria->contrasena_nueva), "%s", clave);
    memset(clave, 0, sizeof(clave));
    int correcto = solicitar(ACTUALIZAR_MI_PERFIL, mensaje);
    if (correcto && nuevo_nombre[0]) snprintf(usuario_actual, sizeof(usuario_actual), "%s", nuevo_nombre);
    mostrar_resultado(correcto, mensaje);
}

/* Trae el propietario ligado a la cuenta de la sesión. 1 = encontrado. */
static int obtener_mi_propietario(Propietario *p)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_PROPIETARIOS, mensaje)) {
        mostrar_resultado(0, mensaje);
        return 0;
    }
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        if (memoria->propietarios[i].id == memoria->id_propietario_sesion) {
            *p = memoria->propietarios[i];
            return 1;
        }
    }
    return 0;
}

/* ===================== 10. Gestión de cuentas (administrador) ===================== */

/* La persona entrega su token; el admin ve a quién pertenece la cuenta,
 * lo compara con la credencial y decide si la activa o la rechaza. */
static void validar_cuenta_con_token(void)
{
    char escrito[TAM_TOKEN_VISIBLE + 8] = {0}, token[TAM_TOKEN], mensaje[TAM_MENSAJE];
    int encontrada = 0;
    while (!encontrada && conexion_activa && !salida_pedida) {
        titulo("Validar cuenta con token");
        mvprintw(5, 3, "Escribe el token que te entrega la persona (por ejemplo K7QM-4XPA).");
        if (!leer_texto(7, "Token", escrito, (int)sizeof(escrito) - 1)) return;
        if (!normalizar_token(escrito, token)) {
            if (mostrar_resultado(0, error_en_token(escrito))) return;
            continue;
        }
        snprintf(memoria->token, sizeof(memoria->token), "%s", token);
        if (solicitar(CONSULTAR_TOKEN, mensaje)) encontrada = 1;
        else if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }
    if (!encontrada) return;

    Usuario cuenta = memoria->usuario_nuevo;
    Propietario p = memoria->propietario;
    char visible[TAM_TOKEN_VISIBLE];
    formatear_token(token, visible);

    titulo("Validar cuenta con token");
    mvprintw(5, 3, "Token:          %s", visible);
    mvprintw(6, 3, "Cuenta:         %s", cuenta.nombre);
    if (p.id > 0) {
        mvprintw(8, 3,  "Tipo:           %s", nombre_tipo_propietario(p.tipo));
        mvprintw(9, 3,  "Identificador:  %s", p.identificador);
        mvprintw(10, 3, "Nombre:         %s %s", p.nombre, p.apellidos);
        mvprintw(11, 3, "Teléfono:       %s", p.telefono[0] ? p.telefono : "-");
        mvprintw(12, 3, "Correo:         %s", p.correo[0] ? p.correo : "-");
        mvprintw(13, 3, "Escuela o área: %s", p.escuela[0] ? p.escuela : "-");
    } else {
        mvprintw(8, 3, "No se encontró el propietario de esta cuenta.");
    }
    attron(A_BOLD);
    mvprintw(15, 3, "Revisa que la credencial de la persona coincida con estos datos.");
    attroff(A_BOLD);

    const char *opciones[] = { "Validar datos y activar la cuenta",
                               "Rechazar: borrar la cuenta y también los datos",
                               "Rechazar: borrar solo la cuenta (los datos se quedan)" };
    const int decisiones[] = { APROBAR_CUENTA, RECHAZAR_CON_DATOS, RECHAZAR_SOLO_CUENTA };
    int decision = elegir_opcion(17, "¿Qué deseas hacer?", opciones, 3, 0);
    if (decision < 0) return;
    if (decision != 0) {
        char pregunta[TAM_USUARIO + 64];
        snprintf(pregunta, sizeof(pregunta), "¿Rechazar la solicitud de \"%s\"?", cuenta.nombre);
        if (!confirmar(pregunta)) return;
    }
    snprintf(memoria->token, sizeof(memoria->token), "%s", token);
    memoria->aprobar = decisiones[decision];
    int correcto = solicitar(VALIDAR_CUENTA, mensaje);
    mostrar_resultado(correcto, mensaje);
}

static void ver_cuentas(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_USUARIOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    const Columna columnas[] = { {"CUENTA (BOLETA)", 8}, {"ROL", 7}, {"ID PROP.", 8}, {"PROPIETARIO", 12},
                                 {"ESTADO", 9} };
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Usuario *u = &memoria->usuarios[i];
        char dueno[2 * TAM_NOMBRE] = "-", id[12] = "-";
        if (u->rol != ROL_ADMIN) {
            nombre_de_propietario(u->id_propietario, dueno, sizeof(dueno));
            snprintf(id, sizeof(id), "%d", u->id_propietario);
        }
        celda(i, 0, u->nombre);
        celda(i, 1, u->rol == ROL_ADMIN ? "Administrador" : "Usuario");
        celda(i, 2, id);
        celda(i, 3, dueno);
        celda(i, 4, u->estado == CUENTA_PENDIENTE ? "Pendiente" : "Activa");
    }
    mostrar_tabla("Cuentas registradas", columnas, 5, total, 0, "No hay cuentas.");
}

static void modificar_cuenta(void)
{
    char objetivo[TAM_USUARIO] = {0}, nuevo_nombre[TAM_USUARIO] = {0};
    char identificador[TAM_IDENT] = {0}, clave[TAM_CLAVE] = {0}, mensaje[TAM_MENSAJE];
    Usuario nuevo;
    memset(&nuevo, 0, sizeof(nuevo));

    titulo("Modificar cuenta");
    if (!leer_texto(5, "Cuenta a modificar (boleta o usuario admin)", objetivo, TAM_USUARIO - 1) || !objetivo[0]) return;
    const char *roles[] = { "Usuario normal", "Administrador" };
    int rol = elegir_opcion(7, "Rol", roles, 2, 0);
    if (rol < 0) return;
    nuevo.rol = rol == 0 ? ROL_USUARIO : ROL_ADMIN;
    mvprintw(7, 2, "Rol: %s", roles[rol]);

    if (nuevo.rol == ROL_ADMIN) {
        if (!leer_texto(9, "Nuevo nombre (vacío = no cambiar)", nuevo_nombre, TAM_USUARIO - 1)) return;
        if (nuevo_nombre[0] && !nombre_usuario_valido(nuevo_nombre)) {
            mostrar_resultado(0, error_en_nombre_usuario(nuevo_nombre));
            return;
        }
    } else {
        /* La cuenta de un usuario se llama como la boleta de su propietario */
        Propietario dueno;
        mvprintw(9, 3, "La cuenta tomará la boleta del propietario como nombre.");
        if (!leer_texto(10, "Boleta / No. empleado / INE del propietario", identificador, TAM_IDENT - 1)) return;
        if (!buscar_propietario_por_identificador(identificador, &dueno, mensaje)) {
            mostrar_resultado(0, mensaje);
            return;
        }
        nuevo.id_propietario = dueno.id;
    }
    move(14, 0);
    clrtobot();
    if (!pedir_contrasena_nueva(14, clave, 1)) return;

    snprintf(nuevo.nombre, sizeof(nuevo.nombre), "%s", nuevo_nombre);
    snprintf(memoria->usuario_objetivo, sizeof(memoria->usuario_objetivo), "%s", objetivo);
    memoria->usuario_nuevo = nuevo;
    snprintf(memoria->contrasena_nueva, sizeof(memoria->contrasena_nueva), "%s", clave);
    memset(clave, 0, sizeof(clave));
    int correcto = solicitar(MODIFICAR_USUARIO, mensaje);
    if (correcto && strcasecmp(objetivo, usuario_actual) == 0 && nuevo_nombre[0])
        snprintf(usuario_actual, sizeof(usuario_actual), "%s", nuevo_nombre);
    mostrar_resultado(correcto, mensaje);
}

static void eliminar_cuenta(void)
{
    char objetivo[TAM_USUARIO] = {0}, mensaje[TAM_MENSAJE], pregunta[TAM_USUARIO + 48];
    titulo("Eliminar cuenta");
    if (!leer_texto(5, "Cuenta que se eliminará (boleta o usuario admin)", objetivo, TAM_USUARIO - 1) || !objetivo[0]) return;
    snprintf(pregunta, sizeof(pregunta), "¿Eliminar la cuenta \"%s\"? No se puede deshacer.", objetivo);
    if (!confirmar(pregunta)) return;
    snprintf(memoria->usuario_objetivo, sizeof(memoria->usuario_objetivo), "%s", objetivo);
    int correcto = solicitar(ELIMINAR_USUARIO, mensaje);
    mostrar_resultado(correcto, mensaje);
}

/* ===================== 11. Comunicación con el servidor ===================== */

/*
 * Pide una operación al servidor. Los datos de entrada ya deben estar en
 * "memoria". Espera la respuesta y devuelve memoria->correcto (1 o 0).
 * Si mensaje no es NULL, copia ahí el texto de la respuesta.
 *
 * El semáforo de turno asegura un solo pedido a la vez (el cliente
 * tiene un solo hilo, pero así queda protegido si se agregan más).
 */
static int solicitar(int operacion, char mensaje[TAM_MENSAJE])
{
    if (conexion_activa) {
        sem_wait(sem_turno);
        memoria->operacion = operacion;
        if (!esperar_respuesta()) conexion_activa = 0;
        sem_post(sem_turno);
    }
    if (!conexion_activa) {
        /* Ya no se envían más pedidos: una respuesta atrasada desordenaría todo */
        memoria->correcto = 0;
        memoria->total = 0;
        snprintf(memoria->mensaje, sizeof(memoria->mensaje), "%s", MENSAJE_SIN_CONEXION);
    }
    if (mensaje) snprintf(mensaje, TAM_MENSAJE, "%s", memoria->mensaje);
    return memoria->correcto;
}

/* Avisa al servidor (sem_peticion) y espera su respuesta (sem_respuesta)
 * hasta ESPERA_RESPUESTA_S segundos. 1 = llegó la respuesta. */
static int esperar_respuesta(void)
{
    if (!cliente_servidor_activo() || sem_post(sem_peticion) == -1) return 0;
    for (int segundo = 0; segundo < ESPERA_RESPUESTA_S; segundo++) {
        int estado = cliente_esperar_respuesta(1000);
        if (estado == 1) return 1;
        if (estado < 0 || !cliente_servidor_activo()) return 0;
    }
    return 0;
}

/* memoria->total, limitado a un rango seguro. */
static int total_recibido(void)
{
    int total = memoria->total;
    if (total < 0) return 0;
    if (total > MAX_REGISTROS) return MAX_REGISTROS;
    return total;
}

/* ===================== 12. Interfaz ===================== */

/* Limpia la pantalla y dibuja la barra superior con el título. */
static void titulo(const char *texto)
{
    erase();
    dibujar_encabezado(texto);
}

/* Barra de arriba, título de la pantalla y línea debajo (sin borrar lo demás). */
static void dibujar_encabezado(const char *texto)
{
    if (texto != titulo_actual) snprintf(titulo_actual, sizeof(titulo_actual), "%s", texto);
    move(0, 0);
    clrtoeol();
    move(2, 0);
    clrtoeol();
    move(3, 0);
    clrtoeol();
    attron(COLOR_PAIR(COLOR_MARCO) | A_BOLD | A_REVERSE);
    mvhline(0, 0, ' ', COLS);
    mvprintw(0, 2, "CONTROL VEHICULAR  |  IPN");
    if (usuario_actual[0] && COLS > 50) mvprintw(0, COLS - 30, "Sesión: %.18s", usuario_actual);
    attroff(COLOR_PAIR(COLOR_MARCO) | A_BOLD | A_REVERSE);
    attron(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    mvprintw(2, 3, "%s", texto);
    attroff(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    attron(COLOR_PAIR(COLOR_MARCO));
    mvhline(3, 2, ACS_HLINE, COLS - 4);
    attroff(COLOR_PAIR(COLOR_MARCO));
}

/* Escribe el texto desde "fila" sin pasar de "ultima_fila", partiéndolo en
 * cada '\n' y donde no quepa en el ancho de la pantalla. Con dibujar = 0 solo
 * cuenta cuántas filas necesita. */
static int dibujar_mensaje(int fila, int ultima_fila, const char *texto, int dibujar)
{
    char copia[TAM_MENSAJE], renglon[TAM_MENSAJE];
    int filas = 0, ancho = COLS - 4 > 20 ? COLS - 4 : 20;
    snprintf(copia, sizeof(copia), "%s", texto);
    char *resto_lineas = NULL;
    for (char *linea = strtok_r(copia, "\n", &resto_lineas); linea != NULL; linea = strtok_r(NULL, "\n", &resto_lineas)) {
        renglon[0] = '\0';
        char *resto_palabras = NULL;
        for (char *palabra = strtok_r(linea, " ", &resto_palabras); palabra != NULL; palabra = strtok_r(NULL, " ", &resto_palabras)) {
            char prueba[TAM_MENSAJE];
            snprintf(prueba, sizeof(prueba), "%s%s%s", renglon, renglon[0] ? " " : "", palabra);
            if (renglon[0] && ancho_en_pantalla(prueba) > ancho) {   /* No cabe: pasar al siguiente renglón */
                if (dibujar && fila + filas <= ultima_fila) mvprintw(fila + filas, 2, "%s", renglon);
                filas++;
                snprintf(renglon, sizeof(renglon), "  %s", palabra);   /* Sangría al continuar */
            } else {
                snprintf(renglon, sizeof(renglon), "%s", prueba);
            }
        }
        if (dibujar && fila + filas <= ultima_fila) mvprintw(fila + filas, 2, "%s", renglon);
        filas++;
    }
    return filas;
}

/* Muestra un mensaje en verde (éxito) o rojo (error) y espera una tecla.
 * Si el mensaje trae varias líneas (por ejemplo, la lista de errores de un
 * formulario) se muestran todas, de abajo hacia arriba.
 * Devuelve 1 si el usuario presionó ESC (quiere regresar). */
static int mostrar_resultado(int correcto, const char *texto)
{
    return mostrar_mensaje(correcto, !correcto, texto);
}

/* Aviso en rojo que no se corrige (por ejemplo, sesión cerrada por el
 * administrador): solo pide ENTER para continuar. */
static void mostrar_aviso(const char *texto)
{
    mostrar_mensaje(0, 0, texto);
}

/* Muestra el mensaje en verde (correcto) o rojo y espera una tecla.
 * se_puede_corregir elige el pie: "corregir / intentar de nuevo" o solo
 * "continuar". Devuelve 1 si se presionó ESC. */
static int mostrar_mensaje(int correcto, int se_puede_corregir, const char *texto)
{
    int inicio = 4, especial = 1;
    wint_t codigo = KEY_RESIZE;
    while (es_cambio_de_tamano(especial, codigo)) {   /* Se redibuja si cambia la ventana */
        int filas = dibujar_mensaje(0, 0, texto, 0);
        inicio = LINES - 3 - (filas - 1);
        if (inicio < 4) inicio = 4;   /* Debajo del título */
        move(inicio - 1, 0);
        clrtobot();
        attron(COLOR_PAIR(correcto ? COLOR_EXITO : COLOR_ERROR) | A_BOLD);
        dibujar_mensaje(inicio, LINES - 3, texto, 1);
        attroff(COLOR_PAIR(correcto ? COLOR_EXITO : COLOR_ERROR) | A_BOLD);
        if (!conexion_activa) {
            mvprintw(LINES - 2, 2, "Presiona ENTER para salir");
            aviso_sin_conexion_visto = 1;   /* Cualquier mensaje con este pie ya avisó */
        }
        else
            pie(se_puede_corregir ? "ENTER: corregir / intentar de nuevo    ESC: regresar" : "Presiona ENTER para continuar",
                se_puede_corregir ? "ENTER: corregir   ESC: regresar" : "ENTER: continuar");
        curs_set(0);
        refresh();
        especial = leer_tecla(&codigo, 0, inicio - 1);
    }
    move(inicio - 1, 0);
    clrtobot();
    return es_escape(especial, codigo);
}

/* Pregunta Sí/No en la parte de abajo, sin borrar lo que hay en pantalla
 * (así se ve a qué se refiere la pregunta). Devuelve 1 solo si eligió "Sí". */
static int confirmar(const char *pregunta)
{
    const char *opciones[] = { "No", "Sí" };
    /* 6 filas desde abajo: pregunta + 2 opciones + pie; con línea separadora arriba */
    return elegir_opcion(FILA_DESDE_ABAJO(6), pregunta, opciones, 2, 0) == 1;
}

/* Instrucciones en la penúltima fila: el texto largo si cabe en el ancho de
 * la terminal; si no, el corto (y si tampoco cabe, se recorta). */
static void pie(const char *largo, const char *corto)
{
    const char *texto = ancho_en_pantalla(largo) <= COLS - 4 ? largo : corto;
    char recorte[ANCHO_FILA] = "";
    agregar_celda(recorte, sizeof(recorte), texto, COLS - 5);
    move(LINES - 2, 0);
    clrtoeol();
    mvprintw(LINES - 2, 2, "%s", recorte);
}

/* Menú de pantalla completa. Devuelve la opción elegida (0..n-1).
 * ESC, Ctrl+C o pérdida de conexión devuelven n-1 (la última: "Regresar"). */
static int menu(const char *nombre, const char *opciones[], int n)
{
    int seleccion = 0, elegida = -1;   /* -1 = todavía no se elige nada */
    if (!conexion_activa || salida_pedida || sesion_expulsada) return n - 1;
    curs_set(0);
    while (elegida == -1) {
        titulo(nombre);
        for (int i = 0; i < n; i++) {
            int fila = 5 + i * 2;
            if (i == seleccion) {
                attron(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
                mvhline(fila, 3, ' ', COLS - 6);
                mvprintw(fila, 5, "> %d) %s", i + 1, opciones[i]);
                attroff(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
            } else {
                mvprintw(fila, 5, "  %d) %s", i + 1, opciones[i]);
            }
        }
        attron(COLOR_PAIR(COLOR_MARCO));
        {
            char largo[96], corto[64];
            snprintf(largo, sizeof(largo), "Flechas: moverse   ENTER: elegir   1-%d: acceso rápido   ESC: regresar", n);
            snprintf(corto, sizeof(corto), "Flechas  ENTER: elegir  1-%d  ESC: regresar", n);
            pie(largo, corto);
        }
        attroff(COLOR_PAIR(COLOR_MARCO));
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 1, 0);   /* Se redibuja completo */
        if (!conexion_activa) {
            mostrar_resultado(0, MENSAJE_SIN_CONEXION);
            elegida = n - 1;
        } else if (salida_pedida || sesion_expulsada || es_escape(especial, codigo)) {
            elegida = n - 1;
        } else if (es_enter(especial, codigo)) {
            elegida = seleccion;
        } else if (especial && codigo == KEY_UP) {
            seleccion = (seleccion - 1 + n) % n;
        } else if (especial && codigo == KEY_DOWN) {
            seleccion = (seleccion + 1) % n;
        } else if (!especial && codigo >= L'1' && codigo < (wint_t)(L'1' + n)) {
            elegida = (int)(codigo - L'1');
        }
    }
    return elegida;
}

/* Lista de opciones dentro de una pantalla (por ejemplo, el tipo de vehículo).
 * "inicial" es la opción marcada al principio. Devuelve la elegida, o -1 con ESC.
 * Con FILA_DESDE_ABAJO(n) la lista va a n filas del final, con una línea
 * separadora arriba, y se acomoda sola si cambia el tamaño de la ventana. */
static int elegir_opcion(int fila_pedida, const char *etiqueta, const char *opciones[], int n, int inicial)
{
    int seleccion = (inicial >= 0 && inicial < n) ? inicial : 0;
    int elegida = -2;   /* -2 = todavía no se elige; -1 = ESC */
    int desde_abajo = fila_pedida < 0;
    int fila = fila_pedida;
    curs_set(0);
    while (elegida == -2) {
        if (desde_abajo) {
            fila = LINES + fila_pedida;
            if (fila < 5) fila = 5;
        }
        move(desde_abajo ? fila - 1 : fila, 0);
        clrtobot();
        if (desde_abajo) {
            attron(COLOR_PAIR(COLOR_MARCO));
            mvhline(fila - 1, 2, ACS_HLINE, COLS - 4);
            attroff(COLOR_PAIR(COLOR_MARCO));
        }
        mvprintw(fila, 2, "%s", etiqueta);
        for (int i = 0; i < n; i++) {
            if (i == seleccion) attron(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
            mvprintw(fila + 1 + i, 4, "%c %d) %s", i == seleccion ? '>' : ' ', i + 1, opciones[i]);
            if (i == seleccion) attroff(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
        }
        {
            char largo[96], corto[64];
            snprintf(largo, sizeof(largo), "Flechas: moverse   ENTER: elegir   1-%d: acceso rápido   ESC: regresar", n);
            snprintf(corto, sizeof(corto), "Flechas  ENTER: elegir  1-%d  ESC: regresar", n);
            pie(largo, corto);
        }
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0, desde_abajo ? fila - 1 : fila);
        if (salida_pedida || es_escape(especial, codigo)) elegida = -1;
        else if (es_enter(especial, codigo)) elegida = seleccion;
        else if (especial && codigo == KEY_UP) seleccion = (seleccion - 1 + n) % n;
        else if (especial && codigo == KEY_DOWN) seleccion = (seleccion + 1) % n;
        else if (!especial && codigo >= L'1' && codigo < (wint_t)(L'1' + n)) elegida = (int)(codigo - L'1');
    }
    move(desde_abajo ? fila - 1 : fila, 0);
    clrtobot();
    return elegida;
}

/* Captura un texto visible. Devuelve 1 con ENTER, 0 con ESC. */
static int leer_texto(int fila, const char *etiqueta, char *destino, int maximo)
{
    return editar_linea(fila, etiqueta, destino, maximo, 0);
}

/* Captura una contraseña mostrando asteriscos. Empieza vacía. */
static int leer_contrasena(int fila, const char *etiqueta, char *destino, int maximo)
{
    destino[0] = '\0';
    int aceptado = editar_linea(fila, etiqueta, destino, maximo, 1);
    if (!aceptado) memset(destino, 0, (size_t)maximo + 1);
    return aceptado;
}

/* Editor de una línea (lo usan leer_texto y leer_contrasena).
 * Conserva lo que ya tenga "destino" para poder corregirlo. */
static int editar_linea(int fila, const char *etiqueta, char *destino, int maximo, int ocultar)
{
    if (maximo < 0) return 0;
    destino[maximo] = '\0';
    move(fila, 0);
    clrtoeol();
    mvprintw(fila, 2, "%s: ", etiqueta);
    int columna = getcurx(stdscr);
    curs_set(1);

    int resultado = -1;   /* -1 = editando; 1 = ENTER; 0 = ESC o Ctrl+C */
    while (resultado == -1) {
        mvprintw(fila, 2, "%s: ", etiqueta);   /* Por si la ventana cambió de tamaño */
        pie("ENTER: aceptar    ESC: regresar    Ctrl+U: borrar todo",
            "ENTER: aceptar  ESC: regresar  Ctrl+U: borrar");
        move(fila, columna);
        clrtoeol();
        if (ocultar) for (int i = ancho_en_pantalla(destino); i > 0; i--) addch('*');
        else addstr(destino);
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0, LINES - 2);   /* Solo el pie es de abajo */
        if (salida_pedida || es_escape(especial, codigo)) resultado = 0;
        else if (es_enter(especial, codigo)) resultado = 1;
        else if (es_borrar(especial, codigo)) borrar_ultimo_caracter(destino);
        else if (!especial && codigo == TECLA_CTRL_U) destino[0] = '\0';
        else if (!especial) agregar_caracter(destino, maximo, codigo);
    }
    curs_set(0);
    return resultado;
}

/* Formulario de varios campos. TAB o flechas cambian de campo; ENTER avanza
 * y en el último campo guarda. Devuelve 1 al guardar, 0 con ESC. */
static int capturar_formulario(const char *titulo_formulario, CampoFormulario campos[], int cantidad)
{
    int actual = 0;
    int resultado = -1;   /* -1 = capturando; 1 = GUARDAR; 0 = ESC o Ctrl+C */
    while (resultado == -1) {
        titulo(titulo_formulario);
        for (int i = 0; i < cantidad; i++) {
            int fila = 5 + i * 2;
            if (fila >= LINES - 4) break;
            if (i == actual) attron(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
            mvhline(fila, 2, ' ', COLS - 4);
            mvprintw(fila, 4, "%s", campos[i].etiqueta);
            if (i == actual) attroff(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
            mvprintw(fila + 1, 6, "%s", campos[i].valor);
        }
        pie("TAB/flechas: cambiar campo   ENTER: siguiente (en el último: GUARDAR)   ESC: cancelar",
            "TAB: otro campo   ENTER: siguiente / GUARDAR   ESC: cancelar");
        move(6 + actual * 2, 6 + ancho_en_pantalla(campos[actual].valor));
        curs_set(1);
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0, 0);   /* Se redibuja completo */
        char *valor = campos[actual].valor;
        if (salida_pedida || es_escape(especial, codigo)) {
            resultado = 0;
        } else if (es_enter(especial, codigo)) {
            if (actual == cantidad - 1) resultado = 1;
            else actual++;
        } else if (especial && codigo == KEY_UP) {
            actual = (actual - 1 + cantidad) % cantidad;
        } else if ((especial && codigo == KEY_DOWN) || (!especial && codigo == L'\t')) {
            actual = (actual + 1) % cantidad;
        } else if (es_borrar(especial, codigo)) {
            borrar_ultimo_caracter(valor);
        } else if (!especial && codigo == TECLA_CTRL_U) {
            valor[0] = '\0';
        } else if (!especial) {
            agregar_caracter(valor, campos[actual].maximo, codigo);
        }
    }
    curs_set(0);
    return resultado;
}

/* Tabla con desplazamiento: muestra las filas que caben y permite moverse
 * con flechas y RePág/AvPág. "inicio" es la primera fila visible (-1 = las
 * últimas). Devuelve LISTA_TERMINADA al salir, o la fila donde iba si cambió
 * el ancho de la ventana (mostrar_tabla vuelve a medir las columnas). */
#define LISTA_TERMINADA (-2)
static int mostrar_lista(const char *titulo_pantalla, const char *encabezado,
                         char filas[][ANCHO_FILA], int total, int inicio, const char *si_vacia)
{
    const int primera = 5;
    int visibles = 1, maximo_inicio = 0, columnas_al_entrar = COLS;
    int resultado = LISTA_TERMINADA - 1;   /* Todavía viendo */
    char recorte[ANCHO_FILA];

    curs_set(0);
    while (resultado == LISTA_TERMINADA - 1) {
        visibles = LINES - primera - 3;   /* Se recalcula: la ventana puede cambiar */
        if (visibles < 1) visibles = 1;
        maximo_inicio = total > visibles ? total - visibles : 0;
        if (inicio < 0 || inicio > maximo_inicio) inicio = maximo_inicio;
        titulo(titulo_pantalla);
        recorte[0] = '\0';
        agregar_celda(recorte, sizeof(recorte), encabezado, COLS - 4);
        attron(A_BOLD | A_UNDERLINE);
        mvprintw(4, 2, "%s", recorte);
        attroff(A_BOLD | A_UNDERLINE);
        if (total == 0) mvprintw(primera + 1, 2, "%s", si_vacia);
        for (int i = 0; i < visibles && inicio + i < total; i++) {
            recorte[0] = '\0';
            agregar_celda(recorte, sizeof(recorte), filas[inicio + i], COLS - 4);
            mvprintw(primera + i, 2, "%s", recorte);
        }
        int ultima = inicio + visibles < total ? inicio + visibles : total;
        attron(COLOR_PAIR(COLOR_MARCO));
        char largo[128], corto[96];
        if (total > visibles) {
            snprintf(largo, sizeof(largo), "Mostrando %d-%d de %d   Flechas/RePág/AvPág: moverse   ENTER o ESC: regresar",
                     inicio + 1, ultima, total);
            snprintf(corto, sizeof(corto), "%d-%d de %d   Flechas/RePág/AvPág   ENTER/ESC: regresar",
                     inicio + 1, ultima, total);
        } else {
            snprintf(largo, sizeof(largo), "Total: %d   ENTER o ESC: regresar", total);
            snprintf(corto, sizeof(corto), "Total: %d   ENTER/ESC: regresar", total);
        }
        pie(largo, corto);
        attroff(COLOR_PAIR(COLOR_MARCO));
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 1, 0);   /* 1: avisa si se cae el servidor */
        if (salida_pedida || es_escape(especial, codigo) || es_enter(especial, codigo)) resultado = LISTA_TERMINADA;
        else if (es_cambio_de_tamano(especial, codigo) && COLS != columnas_al_entrar) resultado = inicio;
        else if (especial) {
            if (codigo == KEY_UP) inicio--;
            else if (codigo == KEY_DOWN) inicio++;
            else if (codigo == KEY_PPAGE) inicio -= visibles;
            else if (codigo == KEY_NPAGE) inicio += visibles;
            else if (codigo == KEY_HOME) inicio = 0;
            else if (codigo == KEY_END) inicio = maximo_inicio;
        }
        if (inicio < 0) inicio = 0;
        if (inicio > maximo_inicio) inicio = maximo_inicio;
    }
    return resultado;
}

/* Guarda el texto de una celda de la tabla que se está armando. */
static void celda(int fila, int columna, const char *texto)
{
    if (fila < 0 || fila >= MAX_REGISTROS || columna < 0 || columna >= MAX_COLUMNAS) return;
    snprintf(celdas[fila][columna], TAM_CELDA, "%s", texto);
}

/* Muestra las celdas[0..total-1] como tabla. Cada columna mide lo que su
 * texto más largo (o su título); si no cabe todo en la terminal, se recortan
 * primero las columnas más anchas, sin bajar de su mínimo. */
static void mostrar_tabla(const char *titulo_pantalla, const Columna columnas[], int n_columnas,
                          int total, int empezar_al_final, const char *si_vacia)
{
    static char filas[MAX_REGISTROS][ANCHO_FILA];
    if (n_columnas > MAX_COLUMNAS) n_columnas = MAX_COLUMNAS;
    if (total > MAX_REGISTROS) total = MAX_REGISTROS;
    int inicio = empezar_al_final ? -1 : 0;   /* -1 = mostrar las últimas filas */

    /* Si cambia el ancho de la ventana se vuelven a medir las columnas */
    while (inicio != LISTA_TERMINADA) {
        char encabezado[ANCHO_FILA] = "";
        int ancho[MAX_COLUMNAS], suma = 0;
        for (int c = 0; c < n_columnas; c++) {
            ancho[c] = ancho_en_pantalla(columnas[c].titulo);
            for (int f = 0; f < total; f++) {
                int w = ancho_en_pantalla(celdas[f][c]);
                if (w > ancho[c]) ancho[c] = w;
            }
            if (ancho[c] < columnas[c].minimo) ancho[c] = columnas[c].minimo;
            suma += ancho[c];
        }
        /* Espacio disponible: la pantalla menos márgenes y un espacio entre columnas */
        int sobra = suma - (COLS - 4 - n_columnas);
        int se_puede = 1;
        while (sobra > 0 && se_puede) {
            int mas_ancha = -1;
            for (int c = 0; c < n_columnas; c++)
                if (ancho[c] > columnas[c].minimo && (mas_ancha < 0 || ancho[c] > ancho[mas_ancha])) mas_ancha = c;
            if (mas_ancha < 0) se_puede = 0;   /* Todas en su mínimo: el resto se corta a la derecha */
            else { ancho[mas_ancha]--; sobra--; }
        }

        for (int c = 0; c < n_columnas; c++) agregar_celda(encabezado, sizeof(encabezado), columnas[c].titulo, ancho[c]);
        for (int f = 0; f < total; f++) {
            filas[f][0] = '\0';
            for (int c = 0; c < n_columnas; c++) agregar_celda(filas[f], ANCHO_FILA, celdas[f][c], ancho[c]);
        }
        inicio = mostrar_lista(titulo_pantalla, encabezado, filas, total, inicio, si_vacia);
    }
}

/* Datos de apoyo que manda el servidor (seguidos, terminan en id 0). */
static const Propietario *propietario_de_apoyo(int id)
{
    const Propietario *encontrado = NULL;
    for (int i = 0; i < MAX_REGISTROS && memoria->propietarios[i].id != 0 && !encontrado; i++)
        if (memoria->propietarios[i].id == id) encontrado = &memoria->propietarios[i];
    return encontrado;
}

static const Vehiculo *vehiculo_de_apoyo(int id)
{
    const Vehiculo *encontrado = NULL;
    for (int i = 0; i < MAX_REGISTROS && memoria->vehiculos[i].id != 0 && !encontrado; i++)
        if (memoria->vehiculos[i].id == id) encontrado = &memoria->vehiculos[i];
    return encontrado;
}

/* "Nombre Apellidos" del propietario, o "-" si no se encuentra. */
static void nombre_de_propietario(int id, char *destino, size_t capacidad)
{
    const Propietario *p = propietario_de_apoyo(id);
    if (p) snprintf(destino, capacidad, "%s %s", p->nombre, p->apellidos);
    else snprintf(destino, capacidad, "-");
}

/* Agrega "texto" a "fila" ocupando exactamente "ancho" columnas en pantalla
 * (recorta si es largo, rellena con espacios si es corto) y un espacio extra.
 * Cuenta columnas reales, así "AUTOMÓVIL" o "Muñoz" no desacomodan la tabla. */
static void agregar_celda(char *fila, size_t capacidad, const char *texto, int ancho)
{
    size_t usado = strlen(fila);
    mbstate_t estado;
    memset(&estado, 0, sizeof(estado));
    int columnas = 0;

    while (*texto != '\0') {
        wchar_t caracter;
        size_t bytes = mbrtowc(&caracter, texto, MB_CUR_MAX, &estado);
        if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0) break;
        int w = wcwidth(caracter);
        if (w < 0) w = 1;
        if (columnas + w > ancho || usado + bytes + 1 >= capacidad) break;
        memcpy(fila + usado, texto, bytes);
        usado += bytes;
        columnas += w;
        texto += bytes;
    }
    while (columnas < ancho + 1 && usado + 1 < capacidad) {   /* Relleno + separador */
        fila[usado++] = ' ';
        columnas++;
    }
    fila[usado] = '\0';
}

/* Cuántas columnas ocupa un texto UTF-8 en la pantalla. */
static int ancho_en_pantalla(const char *texto)
{
    mbstate_t estado;
    memset(&estado, 0, sizeof(estado));
    int columnas = 0;
    while (*texto != '\0') {
        wchar_t caracter;
        size_t bytes = mbrtowc(&caracter, texto, MB_CUR_MAX, &estado);
        if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0) break;
        int w = wcwidth(caracter);
        columnas += w > 0 ? w : 0;
        texto += bytes;
    }
    return columnas;
}

/* Agrega un carácter (puede ocupar varios bytes, como "ñ") si cabe. */
static void agregar_caracter(char *destino, int maximo, wint_t caracter)
{
    if (caracter < 32 || caracter == 127) return;   /* Ignorar teclas de control */
    char bytes[MB_LEN_MAX];
    mbstate_t estado;
    memset(&estado, 0, sizeof(estado));
    size_t cantidad = wcrtomb(bytes, (wchar_t)caracter, &estado);
    size_t usado = strlen(destino);
    if (cantidad == (size_t)-1 || usado + cantidad > (size_t)maximo) return;
    memcpy(destino + usado, bytes, cantidad);
    destino[usado + cantidad] = '\0';
}

/* Borra el último carácter completo (sin partir una "ñ" o "á" a la mitad). */
static void borrar_ultimo_caracter(char *texto)
{
    size_t n = strlen(texto);
    if (n == 0) return;
    n--;
    while (n > 0 && ((unsigned char)texto[n] & 0xC0) == 0x80) n--;
    texto[n] = '\0';
}

/*
 * Espera una tecla. Devuelve 1 si es especial (flechas, etc.) y 0 si es un
 * carácter normal; el código queda en *codigo.
 * Como getch tiene timeout, aquí se revisa periódicamente:
 *   - Ctrl+C (salida_pedida): se devuelve ESC para que todo regrese.
 *   - Si vigilar_servidor es 1 y el servidor murió: también se devuelve ESC.
 *   - Si el admin eliminó o cambió la cuenta de esta sesión: también ESC
 *     (todas las pantallas regresan hasta la bienvenida).
 */
/* "fila_banda": desde qué fila dibuja su parte de abajo la función que llama
 * (pie, mensaje, opciones). Si la ventana cambia de tamaño se restaura lo que
 * había arriba de esa fila y se regresa KEY_RESIZE para que redibuje lo suyo
 * (0 = la función redibuja la pantalla completa). */
static int leer_tecla(wint_t *codigo, int vigilar_servidor, int fila_banda)
{
    int resultado = ERR;   /* ERR = todavía no hay tecla (getch tiene timeout) */
    guardar_pantalla();
    while (resultado == ERR && !salida_pedida && !sesion_expulsada && !(vigilar_servidor && !conexion_activa)) {
        resultado = get_wch(codigo);
        if (resultado == KEY_CODE_YES && *codigo == KEY_RESIZE) {
            esperar_tamano_minimo();
            restaurar_pantalla(fila_banda);
        }
        if (resultado == ERR && vigilar_servidor && conexion_activa && !cliente_servidor_activo())
            conexion_activa = 0;
        if (resultado == ERR && rol_actual != ROL_SIN_SESION && memoria->sesion_cerrada)
            sesion_expulsada = 1;
    }
    if (resultado == KEY_CODE_YES) return 1;
    if (resultado == OK) return 0;
    *codigo = TECLA_ESC;   /* Ctrl+C, servidor caído o sesión cerrada: se comporta como ESC */
    return 0;
}

static int es_cambio_de_tamano(int especial, wint_t codigo)
{
    return especial && codigo == KEY_RESIZE;
}

static int pantalla_muy_chica(void)
{
    return LINES < MIN_FILAS || COLS < MIN_COLUMNAS;
}

/* Mientras la terminal mida menos de MIN_COLUMNAS x MIN_FILAS solo se pide
 * que la agranden. Sale al tener buen tamaño o con Ctrl+C. Si mientras tanto
 * se cae el servidor o se cierra la sesión, se avisa al agrandar. */
static void esperar_tamano_minimo(void)
{
    while (pantalla_muy_chica() && !salida_pedida) {
        const char *lineas[3] = { "La ventana es muy pequeña.", "Agrándala a por lo menos", "" };
        char medida[64];
        snprintf(medida, sizeof(medida), "%d x %d (ahora: %d x %d)", MIN_COLUMNAS, MIN_FILAS, COLS, LINES);
        lineas[2] = medida;
        erase();
        int primera = LINES / 2 - 1;
        if (primera < 0) primera = 0;
        attron(COLOR_PAIR(COLOR_ERROR) | A_BOLD);
        for (int i = 0; i < 3 && primera + i < LINES; i++) {
            int ancho = ancho_en_pantalla(lineas[i]);
            int x = ancho < COLS ? (COLS - ancho) / 2 : 0;
            char recorte[128] = "";
            agregar_celda(recorte, sizeof(recorte), lineas[i], COLS - x - 1 > 0 ? COLS - x - 1 : 1);
            mvprintw(primera + i, x, "%s", recorte);
        }
        attroff(COLOR_PAIR(COLOR_ERROR) | A_BOLD);
        curs_set(0);
        refresh();

        wint_t codigo;
        int resultado = get_wch(&codigo);   /* Espera ESPERA_TECLA_MS como máximo */
        if (resultado == ERR && conexion_activa && !cliente_servidor_activo())
            conexion_activa = 0;
        if (resultado == ERR && rol_actual != ROL_SIN_SESION && memoria->sesion_cerrada)
            sesion_expulsada = 1;
    }
}

/* Copia de la pantalla actual, antes de esperar una tecla. */
static void guardar_pantalla(void)
{
    if (!respaldo) return;
    filas_respaldo = LINES < RESPALDO_FILAS ? LINES : RESPALDO_FILAS;
    columnas_respaldo = COLS < RESPALDO_COLUMNAS ? COLS : RESPALDO_COLUMNAS;
    werase(respaldo);
    copywin(stdscr, respaldo, 0, 0, 0, 0, filas_respaldo - 1, columnas_respaldo - 1, FALSE);
}

/* Después de cambiar el tamaño: pone otra vez lo que había arriba de
 * "fila_banda" (medida con el tamaño anterior) y redibuja la barra de arriba
 * al ancho nuevo. Lo de abajo lo redibuja la función que esperaba la tecla. */
static void restaurar_pantalla(int fila_banda)
{
    erase();
    int filas = fila_banda < filas_respaldo ? fila_banda : filas_respaldo;
    if (filas > LINES) filas = LINES;
    int columnas = columnas_respaldo < COLS ? columnas_respaldo : COLS;
    if (respaldo && filas > 0 && columnas > 0)
        copywin(respaldo, stdscr, 0, 0, 0, 0, filas - 1, columnas - 1, FALSE);
    if (titulo_actual[0] && filas > 3) dibujar_encabezado(titulo_actual);
}

static int es_enter(int especial, wint_t codigo)
{
    return especial ? codigo == KEY_ENTER : (codigo == L'\n' || codigo == L'\r');
}

static int es_escape(int especial, wint_t codigo)
{
    return !especial && codigo == TECLA_ESC;
}

static int es_borrar(int especial, wint_t codigo)
{
    return especial ? codigo == KEY_BACKSPACE : (codigo == 127 || codigo == 8);
}
