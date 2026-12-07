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
#define ANCHO_FILA      256      /* Bytes por fila en las tablas */
#define ESPERA_TECLA_MS 500      /* Cada cuánto se revisa si el servidor sigue vivo */
#define ESPERA_RESPUESTA_S 15    /* Segundos máximos esperando al servidor */

#define MENSAJE_SIN_CONEXION "Se perdió la conexión con el servidor. Cierra el cliente y vuelve a abrirlo."

static int rol_actual = ROL_SIN_SESION;
static int conexion_activa = 1;                  /* 0 cuando el servidor deja de responder */
static char usuario_actual[TAM_USUARIO];
static volatile sig_atomic_t salida_pedida = 0;  /* 1 al presionar Ctrl+C */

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
static void registrar_propietario(void);
static void ver_propietarios(void);
static void modificar_propietario(void);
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
static int  mostrar_resultado(int correcto, const char *texto);
static int  confirmar(const char *pregunta);
static int  menu(const char *nombre, const char *opciones[], int n);
static int  elegir_opcion(int fila, const char *etiqueta, const char *opciones[], int n, int inicial);
static int  leer_texto(int fila, const char *etiqueta, char *destino, int maximo);
static int  leer_contrasena(int fila, const char *etiqueta, char *destino, int maximo);
static int  editar_linea(int fila, const char *etiqueta, char *destino, int maximo, int ocultar);
static int  capturar_formulario(const char *titulo_formulario, CampoFormulario campos[], int cantidad);
static void mostrar_lista(const char *titulo_pantalla, const char *encabezado,
                          char filas[][ANCHO_FILA], int total, int empezar_al_final, const char *si_vacia);
static void agregar_celda(char *fila, size_t capacidad, const char *texto, int ancho);
static int  ancho_en_pantalla(const char *texto);
static void agregar_caracter(char *destino, int maximo, wint_t caracter);
static void borrar_ultimo_caracter(char *texto);
static int  leer_tecla(wint_t *codigo, int vigilar_servidor);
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

    signal(SIGINT, pedir_salida);
    iniciar_pantalla();
    menu_bienvenida();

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
    const char *opciones[] = { "Iniciar sesión", "Crear cuenta (si ya estás registrado como propietario)", "Salir" };
    while (conexion_activa && !salida_pedida) {
        int opcion = menu("Bienvenido", opciones, 3);
        if (opcion == 0) {
            if (!iniciar_sesion()) continue;
            if (rol_actual == ROL_ADMIN) panel_administrador();
            else panel_usuario();
            if (conexion_activa) cerrar_sesion();
        } else if (opcion == 1) {
            crear_cuenta();
        } else if (!conexion_activa || salida_pedida || confirmar("¿Salir del programa?")) {
            return;
        }
    }
}

static void panel_administrador(void)
{
    const char *opciones[] = { "Propietarios", "Vehículos", "Control de acceso (entradas y salidas)",
                               "Gestión de cuentas", "Mi perfil", "Cerrar sesión" };
    char nombre[TAM_USUARIO + 48];
    while (conexion_activa && !salida_pedida) {
        snprintf(nombre, sizeof(nombre), "Panel de ADMINISTRADOR  (%s)", usuario_actual);
        switch (menu(nombre, opciones, 6)) {
        case 0: menu_propietarios(); break;
        case 1: menu_vehiculos(); break;
        case 2: menu_control_acceso(); break;
        case 3: menu_gestion_cuentas(); break;
        case 4: menu_mi_perfil(); break;
        default:
            if (!conexion_activa || salida_pedida || confirmar("¿Cerrar sesión?")) return;
        }
    }
}

static void panel_usuario(void)
{
    const char *opciones[] = { "Mis vehículos", "Mi perfil", "Cerrar sesión" };
    char nombre[TAM_USUARIO + 48];
    while (conexion_activa && !salida_pedida) {
        snprintf(nombre, sizeof(nombre), "Panel de USUARIO  (%s)", usuario_actual);
        switch (menu(nombre, opciones, 3)) {
        case 0: ver_vehiculos(); break;
        case 1: menu_mi_perfil(); break;
        default:
            if (!conexion_activa || salida_pedida || confirmar("¿Cerrar sesión?")) return;
        }
    }
}

static void menu_propietarios(void)
{
    const char *opciones[] = { "Registrar propietario", "Ver propietarios", "Modificar propietario", "Regresar" };
    int opcion;
    while ((opcion = menu("Propietarios", opciones, 4)) != 3) {
        if (opcion == 0) registrar_propietario();
        else if (opcion == 1) ver_propietarios();
        else modificar_propietario();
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
    const char *opciones[] = { "Registrar entrada", "Registrar salida", "Ver historial", "Regresar" };
    int opcion;
    while ((opcion = menu("Control de acceso", opciones, 4)) != 3) {
        if (opcion == 0) registrar_movimiento(MOVIMIENTO_ENTRADA);
        else if (opcion == 1) registrar_movimiento(MOVIMIENTO_SALIDA);
        else ver_historial();
    }
}

static void menu_mi_perfil(void)
{
    if (rol_actual == ROL_USUARIO) {
        const char *opciones[] = { "Ver mi información", "Modificar mis datos personales",
                                   "Cambiar usuario o contraseña", "Regresar" };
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
    const char *opciones[] = { "Validar cuenta con token", "Crear cuenta", "Ver cuentas",
                               "Modificar cuenta", "Eliminar cuenta", "Regresar" };
    int opcion;
    while ((opcion = menu("Gestión de cuentas", opciones, 6)) != 5) {
        if (opcion == 0) validar_cuenta_con_token();
        else if (opcion == 1) crear_cuenta();
        else if (opcion == 2) ver_cuentas();
        else if (opcion == 3) modificar_cuenta();
        else eliminar_cuenta();
    }
}

/* ===================== 5. Sesión y creación de cuentas ===================== */

/* Devuelve 1 si la sesión se inició. */
static int iniciar_sesion(void)
{
    char usuario[TAM_USUARIO] = {0}, contrasena[TAM_CLAVE] = {0}, mensaje[TAM_MENSAJE];
    titulo("Iniciar sesión");
    if (!leer_texto(5, "Usuario", usuario, (int)sizeof(usuario) - 1)) return 0;
    if (!leer_contrasena(7, "Contraseña", contrasena, (int)sizeof(contrasena) - 1)) return 0;

    snprintf(memoria->usuario, sizeof(memoria->usuario), "%s", usuario);
    snprintf(memoria->contrasena, sizeof(memoria->contrasena), "%s", contrasena);
    memset(contrasena, 0, sizeof(contrasena));
    memset(memoria->token, 0, sizeof(memoria->token));
    int correcto = solicitar(INICIAR_SESION, mensaje);
    memset(memoria->contrasena, 0, sizeof(memoria->contrasena));

    rol_actual = correcto ? memoria->rol : ROL_SIN_SESION;
    if (correcto) snprintf(usuario_actual, sizeof(usuario_actual), "%s", usuario);
    else if (conexion_activa && memoria->token[0]) mostrar_token(usuario, memoria->token, 0);   /* Cuenta pendiente */
    else mostrar_resultado(0, mensaje);   /* Si entró, va directo al panel */
    return correcto;
}

static void cerrar_sesion(void)
{
    solicitar(CERRAR_SESION, NULL);
    rol_actual = ROL_SIN_SESION;
    usuario_actual[0] = '\0';
}

/* Crea una cuenta de USUARIO ligada a un propietario ya registrado.
 * La usan las personas sin sesión (la cuenta queda pendiente hasta que el
 * administrador la active con el token) y también el administrador
 * (la cuenta queda activa de una vez). */
static void crear_cuenta(void)
{
    char identificador[TAM_IDENT] = {0}, mensaje[TAM_MENSAJE];
    char nombre[TAM_USUARIO] = {0}, clave[TAM_CLAVE] = {0};

    /* Paso 1: el propietario debe existir */
    while (1) {
        titulo("Crear cuenta  -  Paso 1 de 3: propietario");
        mvprintw(5, 3, "La cuenta se liga a un propietario que el administrador ya registró.");
        if (!leer_texto(7, "Boleta / No. de empleado / INE", identificador, TAM_IDENT - 1)) return;
        if (!identificador_valido(identificador)) {
            if (mostrar_resultado(0, "Escribe al menos 3 letras o números, sin espacios.")) return;
            continue;
        }
        memset(&memoria->propietario, 0, sizeof(memoria->propietario));
        snprintf(memoria->propietario.identificador, sizeof(memoria->propietario.identificador), "%s", identificador);
        if (solicitar(VALIDAR_PROPIETARIO, mensaje)) break;
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }

    while (1) {
        /* Paso 2: nombre de usuario */
        titulo("Crear cuenta  -  Paso 2 de 3: nombre de usuario");
        mvprintw(5, 3, "De 4 a 31 caracteres: letras, números, punto, guion o guion bajo.");
        if (!leer_texto(7, "Nombre de usuario", nombre, TAM_USUARIO - 1)) return;
        if (!nombre_usuario_valido(nombre)) {
            if (mostrar_resultado(0, "Ese nombre no es válido. Revisa los requisitos de arriba.")) return;
            continue;
        }

        /* Paso 3: contraseña */
        titulo("Crear cuenta  -  Paso 3 de 3: contraseña");
        if (!pedir_contrasena_nueva(5, clave, 0)) return;

        memset(&memoria->usuario_nuevo, 0, sizeof(memoria->usuario_nuevo));
        snprintf(memoria->usuario_nuevo.nombre, sizeof(memoria->usuario_nuevo.nombre), "%s", nombre);
        memoria->usuario_nuevo.rol = ROL_USUARIO;
        snprintf(memoria->contrasena_nueva, sizeof(memoria->contrasena_nueva), "%s", clave);
        memset(clave, 0, sizeof(clave));
        memset(&memoria->propietario, 0, sizeof(memoria->propietario));
        snprintf(memoria->propietario.identificador, sizeof(memoria->propietario.identificador), "%s", identificador);

        memset(memoria->token, 0, sizeof(memoria->token));
        if (solicitar(CREAR_USUARIO, mensaje)) {
            if (memoria->token[0]) mostrar_token(nombre, memoria->token, 1);
            else mostrar_resultado(1, mensaje);
            return;
        }
        /* Error (por ejemplo, nombre ocupado): ENTER vuelve al paso 2, ESC sale */
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }
}

/* Pide contraseña + confirmación y revisa requisitos.
 * Si permitir_vacia es 1, dejarla vacía significa "no cambiarla".
 * Devuelve 1 si quedó lista (o vacía permitida), 0 si se canceló. */
static int pedir_contrasena_nueva(int fila, char clave[TAM_CLAVE], int permitir_vacia)
{
    char confirmar_clave[TAM_CLAVE];
    while (1) {
        memset(clave, 0, TAM_CLAVE);
        memset(confirmar_clave, 0, sizeof(confirmar_clave));
        mvprintw(fila, 3, "Requisitos: 8 o más caracteres, con mayúscula, minúscula,");
        mvprintw(fila + 1, 3, "número y símbolo (ejemplo: Auto2026!).%s",
                 permitir_vacia ? "  Vacía = no cambiarla." : "");
        if (!leer_contrasena(fila + 3, "Contraseña", clave, TAM_CLAVE - 1)) return 0;
        if (clave[0] == '\0' && permitir_vacia) return 1;
        if (!contrasena_cumple_requisitos(clave)) {
            if (mostrar_resultado(0, "La contraseña no cumple los requisitos. Inténtalo de nuevo.")) break;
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
    titulo(recien_creada ? "Cuenta creada: falta activarla" : "Cuenta pendiente de activación");
    mvprintw(5, 3, "Cuenta: %s", cuenta);
    mvprintw(7, 3, "Tu token de activación es:");
    attron(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    mvprintw(9, 8, "%s", visible);
    attroff(COLOR_PAIR(COLOR_TITULO) | A_BOLD);
    mvprintw(11, 3, "Para activar tu cuenta:");
    mvprintw(12, 5, "1. Anota este token.");
    mvprintw(13, 5, "2. Llévalo al administrador con tu credencial (boleta, gafete o INE).");
    mvprintw(14, 5, "3. Cuando la active, podrás iniciar sesión.");
    mvprintw(16, 3, "Si lo pierdes, intenta iniciar sesión y se mostrará de nuevo.");
    mostrar_resultado(1, "");
}

/* ===================== 6. Propietarios ===================== */

static void registrar_propietario(void)
{
    Propietario p;
    char mensaje[TAM_MENSAJE];
    memset(&p, 0, sizeof(p));

    titulo("Registrar propietario");
    p.tipo = elegir_opcion(5, "Tipo de propietario", tipos_propietario, NUM_TIPOS_PROPIETARIO, 0);
    if (p.tipo < 0) return;

    CampoFormulario campos[] = {
        {"Boleta / No. de empleado / INE", p.identificador, TAM_IDENT - 1},
        {"Nombre(s)",                      p.nombre,        TAM_NOMBRE - 1},
        {"Apellidos",                      p.apellidos,     TAM_NOMBRE - 1},
        {"Teléfono, 10 dígitos (opcional)", p.telefono,     TAM_TELEFONO - 1},
        {"Correo (opcional)",              p.correo,        TAM_CORREO - 1},
        {"Escuela o área (opcional)",      p.escuela,       TAM_ESCUELA - 1}
    };
    while (1) {
        if (!capturar_formulario("Registrar propietario - datos", campos, 6)) return;
        const char *error = error_en_propietario(&p);
        if (error) {   /* Los datos se conservan para corregir solo lo necesario */
            if (mostrar_resultado(0, error)) return;
            continue;
        }
        memoria->propietario = p;
        int correcto = solicitar(ALTA_PROPIETARIO, mensaje);
        if (mostrar_resultado(correcto, mensaje) || correcto || !conexion_activa) return;
    }
}

static void ver_propietarios(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_PROPIETARIOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    static char filas[MAX_REGISTROS][ANCHO_FILA];
    char encabezado[ANCHO_FILA] = "";
    agregar_celda(encabezado, sizeof(encabezado), "ID", 4);
    agregar_celda(encabezado, sizeof(encabezado), "TIPO", 10);
    agregar_celda(encabezado, sizeof(encabezado), "IDENTIFICADOR", 14);
    agregar_celda(encabezado, sizeof(encabezado), "NOMBRE", 30);
    agregar_celda(encabezado, sizeof(encabezado), "TELÉFONO", 10);

    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Propietario *p = &memoria->propietarios[i];
        char id[12], nombre[2 * TAM_NOMBRE];
        snprintf(id, sizeof(id), "%d", p->id);
        snprintf(nombre, sizeof(nombre), "%s %s", p->nombre, p->apellidos);
        filas[i][0] = '\0';
        agregar_celda(filas[i], ANCHO_FILA, id, 4);
        agregar_celda(filas[i], ANCHO_FILA, nombre_tipo_propietario(p->tipo), 10);
        agregar_celda(filas[i], ANCHO_FILA, p->identificador, 14);
        agregar_celda(filas[i], ANCHO_FILA, nombre, 30);
        agregar_celda(filas[i], ANCHO_FILA, p->telefono[0] ? p->telefono : "-", 10);
    }
    mostrar_lista("Propietarios registrados", encabezado, filas, total, 0, "No hay propietarios registrados.");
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
    while (1) {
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

/* Pide el ID de un propietario y lo busca en la lista. 1 = encontrado. */
static int pedir_propietario_por_id(Propietario *encontrado)
{
    char entrada[12] = {0}, mensaje[TAM_MENSAJE];
    int id;
    if (!leer_texto(5, "ID del propietario (columna ID en \"Ver propietarios\")", entrada, (int)sizeof(entrada) - 1))
        return 0;
    if (!convertir_entero(entrada, &id) || id < 1) { mostrar_resultado(0, "El ID debe ser un número, por ejemplo 3."); return 0; }

    if (!solicitar(LISTA_PROPIETARIOS, mensaje)) { mostrar_resultado(0, mensaje); return 0; }
    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        if (memoria->propietarios[i].id == id) {
            *encontrado = memoria->propietarios[i];
            return 1;
        }
    }
    mostrar_resultado(0, "No existe un propietario con ese ID");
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
    while (1) {
        titulo("Registrar vehículo  -  dueño");
        if (!leer_texto(5, "Boleta / No. de empleado / INE del dueño", identificador, TAM_IDENT - 1)) return;
        if (!identificador_valido(identificador)) {
            if (mostrar_resultado(0, "Escribe al menos 3 letras o números, sin espacios.")) return;
            continue;
        }
        if (buscar_propietario_por_identificador(identificador, &dueno, mensaje)) break;
        if (mostrar_resultado(0, "No se encontró ese propietario. Regístralo primero en \"Propietarios\".") ||
            !conexion_activa)
            return;
    }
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

    static char filas[MAX_REGISTROS][ANCHO_FILA];
    char encabezado[ANCHO_FILA] = "";
    agregar_celda(encabezado, sizeof(encabezado), "ID", 3);
    agregar_celda(encabezado, sizeof(encabezado), "PLACA", 10);
    agregar_celda(encabezado, sizeof(encabezado), "TIPO", 11);
    agregar_celda(encabezado, sizeof(encabezado), "MARCA", 10);
    agregar_celda(encabezado, sizeof(encabezado), "MODELO", 10);
    agregar_celda(encabezado, sizeof(encabezado), "AÑO", 4);
    agregar_celda(encabezado, sizeof(encabezado), "COLOR", 8);
    agregar_celda(encabezado, sizeof(encabezado), "DUEÑO", 18);

    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Vehiculo *v = &memoria->vehiculos[i];
        char id[12], anio[12] = "-", dueno[2 * TAM_NOMBRE] = "-";
        snprintf(id, sizeof(id), "%d", v->id);
        if (v->anio > 0) snprintf(anio, sizeof(anio), "%d", v->anio);
        /* En esta respuesta el servidor pone al propietario con id N en propietarios[N-1] */
        if (v->id_propietario >= 1 && v->id_propietario <= MAX_REGISTROS) {
            const Propietario *p = &memoria->propietarios[v->id_propietario - 1];
            if (p->id == v->id_propietario) snprintf(dueno, sizeof(dueno), "%s %s", p->nombre, p->apellidos);
        }
        filas[i][0] = '\0';
        agregar_celda(filas[i], ANCHO_FILA, id, 3);
        agregar_celda(filas[i], ANCHO_FILA, v->placa, 10);
        agregar_celda(filas[i], ANCHO_FILA, nombre_tipo_vehiculo(v->tipo), 11);
        agregar_celda(filas[i], ANCHO_FILA, v->marca, 10);
        agregar_celda(filas[i], ANCHO_FILA, v->modelo[0] ? v->modelo : "-", 10);
        agregar_celda(filas[i], ANCHO_FILA, anio, 4);
        agregar_celda(filas[i], ANCHO_FILA, v->color[0] ? v->color : "-", 8);
        agregar_celda(filas[i], ANCHO_FILA, dueno, 18);
    }
    mostrar_lista(rol_actual == ROL_ADMIN ? "Vehículos registrados" : "Mis vehículos",
                  encabezado, filas, total, 0, "No hay vehículos registrados.");
}

static void modificar_vehiculo(void)
{
    Vehiculo v;
    char entrada[12] = {0}, mensaje[TAM_MENSAJE], identificador[TAM_IDENT] = {0};
    int id, encontrado = 0;

    titulo("Modificar vehículo");
    if (!leer_texto(5, "ID del vehículo (columna ID en \"Ver vehículos\")", entrada, (int)sizeof(entrada) - 1)) return;
    if (!convertir_entero(entrada, &id) || id < 1) { mostrar_resultado(0, "El ID debe ser un número, por ejemplo 3."); return; }

    /* Buscar el vehículo y el identificador de su dueño (la lista trae ambos) */
    if (!solicitar(LISTA_VEHICULOS, mensaje)) { mostrar_resultado(0, mensaje); return; }
    int total = total_recibido();
    for (int i = 0; i < total && !encontrado; i++) {
        if (memoria->vehiculos[i].id == id) { v = memoria->vehiculos[i]; encontrado = 1; }
    }
    if (!encontrado) { mostrar_resultado(0, "No existe un vehículo con ese ID"); return; }
    if (v.id_propietario >= 1 && v.id_propietario <= MAX_REGISTROS)
        snprintf(identificador, sizeof(identificador), "%s", memoria->propietarios[v.id_propietario - 1].identificador);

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

    while (1) {
        if (!capturar_formulario(titulo_formulario, campos, cantidad)) return 0;

        /* Revisar año y demás datos antes de molestar al servidor */
        v->anio = 0;
        if (anio[0] && !convertir_entero(anio, &v->anio)) {
            if (mostrar_resultado(0, "Año: escribe solo números, por ejemplo 2020.")) return 0;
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
                if (mostrar_resultado(0, "No existe un propietario con ese identificador.") || !conexion_activa) return 0;
                continue;
            }
            v->id_propietario = dueno.id;
        }

        memoria->vehiculo = *v;
        if (solicitar(v->id == 0 ? ALTA_VEHICULO : MODIFICAR_VEHICULO, mensaje)) return 1;
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return 0;
    }
}

/* ===================== 8. Control de acceso ===================== */

static void registrar_movimiento(int tipo)
{
    const char *nombre = tipo == MOVIMIENTO_ENTRADA ? "Registrar ENTRADA" : "Registrar SALIDA";
    char entrada[TAM_PLACA] = {0}, mensaje[TAM_MENSAJE];

    while (1) {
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
            if (mostrar_resultado(0, "Escribe una placa válida (5 a 10 caracteres) o el ID del vehículo.")) return;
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

static void ver_historial(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_MOVIMIENTOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    static char filas[MAX_REGISTROS][ANCHO_FILA];
    char encabezado[ANCHO_FILA] = "";
    agregar_celda(encabezado, sizeof(encabezado), "ID", 4);
    agregar_celda(encabezado, sizeof(encabezado), "MOVIMIENTO", 10);
    agregar_celda(encabezado, sizeof(encabezado), "PLACA", 10);
    agregar_celda(encabezado, sizeof(encabezado), "FECHA Y HORA", 19);
    agregar_celda(encabezado, sizeof(encabezado), "REGISTRÓ", 16);

    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Movimiento *m = &memoria->movimientos[i];
        char id[12];
        snprintf(id, sizeof(id), "%d", m->id);
        filas[i][0] = '\0';
        agregar_celda(filas[i], ANCHO_FILA, id, 4);
        agregar_celda(filas[i], ANCHO_FILA, m->tipo == MOVIMIENTO_ENTRADA ? "Entrada" : "Salida", 10);
        agregar_celda(filas[i], ANCHO_FILA, m->placa, 10);
        agregar_celda(filas[i], ANCHO_FILA, m->fecha, 19);
        agregar_celda(filas[i], ANCHO_FILA, m->usuario, 16);
    }
    /* Empieza al final para ver primero lo más reciente */
    mostrar_lista("Historial de entradas y salidas", encabezado, filas, total, 1,
                  "Todavía no hay movimientos registrados.");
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
    while (1) {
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
    titulo("Cambiar usuario o contraseña");
    mvprintw(5, 3, "Usuario actual: %s   (deja un campo vacío para no cambiarlo)", usuario_actual);
    if (!leer_texto(7, "Nuevo usuario", nuevo_nombre, TAM_USUARIO - 1)) return;
    if (nuevo_nombre[0] && !nombre_usuario_valido(nuevo_nombre)) {
        mostrar_resultado(0, "Nombre de usuario: 4 a 31 letras, números, punto, guion o guion bajo");
        return;
    }
    if (!pedir_contrasena_nueva(9, clave, 1)) return;
    if (!nuevo_nombre[0] && !clave[0]) { mostrar_resultado(0, "No cambiaste nada."); return; }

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
    while (1) {
        titulo("Validar cuenta con token");
        mvprintw(5, 3, "Escribe el token que te entrega la persona (por ejemplo K7QM-4XPA).");
        if (!leer_texto(7, "Token", escrito, (int)sizeof(escrito) - 1)) return;
        if (!normalizar_token(escrito, token)) {
            if (mostrar_resultado(0, "El token tiene 8 letras o números (el guion es opcional).")) return;
            continue;
        }
        snprintf(memoria->token, sizeof(memoria->token), "%s", token);
        if (solicitar(CONSULTAR_TOKEN, mensaje)) break;
        if (mostrar_resultado(0, mensaje) || !conexion_activa) return;
    }

    Usuario cuenta = memoria->usuario_nuevo;
    Propietario p = memoria->propietario;
    char visible[TAM_TOKEN_VISIBLE];
    formatear_token(token, visible);

    titulo("Validar cuenta con token");
    mvprintw(5, 3, "Token:          %s", visible);
    mvprintw(6, 3, "Cuenta:         %s", cuenta.nombre);
    if (p.id > 0) {
        mvprintw(8, 3,  "Propietario:    %s %s", p.nombre, p.apellidos);
        mvprintw(9, 3,  "Tipo:           %s", nombre_tipo_propietario(p.tipo));
        mvprintw(10, 3, "Identificador:  %s", p.identificador);
    } else {
        mvprintw(8, 3, "No se encontró el propietario de esta cuenta.");
    }
    attron(A_BOLD);
    mvprintw(12, 3, "Revisa que la credencial de la persona coincida con estos datos.");
    attroff(A_BOLD);

    const char *opciones[] = { "Activar la cuenta", "Rechazar y eliminar la cuenta" };
    int decision = elegir_opcion(14, "¿Qué deseas hacer?", opciones, 2, 0);
    if (decision < 0) return;
    if (decision == 1) {
        char pregunta[TAM_USUARIO + 64];
        snprintf(pregunta, sizeof(pregunta), "¿Rechazar y eliminar la cuenta \"%s\"?", cuenta.nombre);
        if (!confirmar(pregunta)) return;
    }
    snprintf(memoria->token, sizeof(memoria->token), "%s", token);
    memoria->aprobar = decision == 0;
    int correcto = solicitar(VALIDAR_CUENTA, mensaje);
    mostrar_resultado(correcto, mensaje);
}

static void ver_cuentas(void)
{
    char mensaje[TAM_MENSAJE];
    if (!solicitar(LISTA_USUARIOS, mensaje)) { mostrar_resultado(0, mensaje); return; }

    static char filas[MAX_REGISTROS][ANCHO_FILA];
    char encabezado[ANCHO_FILA] = "";
    agregar_celda(encabezado, sizeof(encabezado), "USUARIO", 24);
    agregar_celda(encabezado, sizeof(encabezado), "ROL", 14);
    agregar_celda(encabezado, sizeof(encabezado), "ID PROPIETARIO", 16);
    agregar_celda(encabezado, sizeof(encabezado), "ESTADO", 10);

    int total = total_recibido();
    for (int i = 0; i < total; i++) {
        const Usuario *u = &memoria->usuarios[i];
        char id[12] = "-";
        if (u->rol != ROL_ADMIN) snprintf(id, sizeof(id), "%d", u->id_propietario);
        filas[i][0] = '\0';
        agregar_celda(filas[i], ANCHO_FILA, u->nombre, 24);
        agregar_celda(filas[i], ANCHO_FILA, u->rol == ROL_ADMIN ? "Administrador" : "Usuario", 14);
        agregar_celda(filas[i], ANCHO_FILA, id, 16);
        agregar_celda(filas[i], ANCHO_FILA, u->estado == CUENTA_PENDIENTE ? "Pendiente" : "Activa", 10);
    }
    mostrar_lista("Cuentas registradas", encabezado, filas, total, 0, "No hay cuentas.");
}

static void modificar_cuenta(void)
{
    char objetivo[TAM_USUARIO] = {0}, nuevo_nombre[TAM_USUARIO] = {0};
    char identificador[TAM_IDENT] = {0}, clave[TAM_CLAVE] = {0}, mensaje[TAM_MENSAJE];
    Usuario nuevo;
    memset(&nuevo, 0, sizeof(nuevo));

    titulo("Modificar cuenta");
    if (!leer_texto(5, "Cuenta a modificar (ver \"Ver cuentas\")", objetivo, TAM_USUARIO - 1) || !objetivo[0]) return;
    if (!leer_texto(6, "Nuevo nombre (vacío = no cambiar)", nuevo_nombre, TAM_USUARIO - 1)) return;
    if (nuevo_nombre[0] && !nombre_usuario_valido(nuevo_nombre)) {
        mostrar_resultado(0, "Nombre de usuario: 4 a 31 letras, números, punto, guion o guion bajo");
        return;
    }
    const char *roles[] = { "Usuario normal", "Administrador" };
    int rol = elegir_opcion(8, "Rol", roles, 2, 0);
    if (rol < 0) return;
    nuevo.rol = rol == 0 ? ROL_USUARIO : ROL_ADMIN;

    if (nuevo.rol == ROL_USUARIO) {
        /* Se pide la boleta (igual que en el resto del sistema) y se obtiene el ID */
        Propietario dueno;
        if (!leer_texto(12, "Boleta / No. empleado / INE del propietario", identificador, TAM_IDENT - 1)) return;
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
    if (correcto && strcmp(objetivo, usuario_actual) == 0 && nuevo_nombre[0])
        snprintf(usuario_actual, sizeof(usuario_actual), "%s", nuevo_nombre);
    mostrar_resultado(correcto, mensaje);
}

static void eliminar_cuenta(void)
{
    char objetivo[TAM_USUARIO] = {0}, mensaje[TAM_MENSAJE], pregunta[TAM_USUARIO + 48];
    titulo("Eliminar cuenta");
    if (!leer_texto(5, "Cuenta que se eliminará", objetivo, TAM_USUARIO - 1) || !objetivo[0]) return;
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

/* Muestra un mensaje en verde (éxito) o rojo (error) y espera una tecla.
 * Devuelve 1 si el usuario presionó ESC (quiere regresar). */
static int mostrar_resultado(int correcto, const char *texto)
{
    move(LINES - 3, 0);
    clrtobot();
    attron(COLOR_PAIR(correcto ? COLOR_EXITO : COLOR_ERROR) | A_BOLD);
    mvprintw(LINES - 3, 2, "%s", texto);
    attroff(COLOR_PAIR(correcto ? COLOR_EXITO : COLOR_ERROR) | A_BOLD);
    if (!conexion_activa)
        mvprintw(LINES - 2, 2, "Presiona ENTER para salir");
    else
        mvprintw(LINES - 2, 2, correcto ? "Presiona ENTER para continuar"
                                        : "ENTER: corregir / intentar de nuevo    ESC: regresar");
    curs_set(0);
    refresh();
    wint_t codigo;
    int especial = leer_tecla(&codigo, 0);
    move(LINES - 3, 0);
    clrtobot();
    return es_escape(especial, codigo);
}

/* Pregunta Sí/No. Devuelve 1 solo si eligió "Sí". */
static int confirmar(const char *pregunta)
{
    const char *opciones[] = { "No", "Sí" };
    titulo("Confirmar");
    return elegir_opcion(5, pregunta, opciones, 2, 0) == 1;
}

/* Menú de pantalla completa. Devuelve la opción elegida (0..n-1).
 * ESC, Ctrl+C o pérdida de conexión devuelven n-1 (la última: "Regresar"). */
static int menu(const char *nombre, const char *opciones[], int n)
{
    int seleccion = 0;
    if (!conexion_activa || salida_pedida) return n - 1;
    curs_set(0);
    while (1) {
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
        mvprintw(LINES - 2, 2, "Flechas: moverse   ENTER: elegir   1-%d: acceso rápido   ESC: regresar", n);
        attroff(COLOR_PAIR(COLOR_MARCO));
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 1);
        if (!conexion_activa) {
            mostrar_resultado(0, MENSAJE_SIN_CONEXION);
            return n - 1;
        }
        if (salida_pedida || es_escape(especial, codigo)) return n - 1;
        if (es_enter(especial, codigo)) return seleccion;
        if (especial && codigo == KEY_UP) seleccion = (seleccion - 1 + n) % n;
        else if (especial && codigo == KEY_DOWN) seleccion = (seleccion + 1) % n;
        else if (!especial && codigo >= L'1' && codigo < (wint_t)(L'1' + n)) return (int)(codigo - L'1');
    }
}

/* Lista de opciones dentro de una pantalla (por ejemplo, el tipo de vehículo).
 * "inicial" es la opción marcada al principio. Devuelve la elegida, o -1 con ESC. */
static int elegir_opcion(int fila, const char *etiqueta, const char *opciones[], int n, int inicial)
{
    int seleccion = (inicial >= 0 && inicial < n) ? inicial : 0;
    curs_set(0);
    while (1) {
        move(fila, 0);
        clrtobot();
        mvprintw(fila, 2, "%s", etiqueta);
        for (int i = 0; i < n; i++) {
            if (i == seleccion) attron(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
            mvprintw(fila + 1 + i, 4, "%c %d) %s", i == seleccion ? '>' : ' ', i + 1, opciones[i]);
            if (i == seleccion) attroff(COLOR_PAIR(COLOR_SELECCION) | A_BOLD);
        }
        mvprintw(LINES - 2, 2, "Flechas: moverse   ENTER: elegir   1-%d: acceso rápido   ESC: regresar", n);
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0);
        int elegida = -2;
        if (salida_pedida || es_escape(especial, codigo)) elegida = -1;
        else if (es_enter(especial, codigo)) elegida = seleccion;
        else if (especial && codigo == KEY_UP) seleccion = (seleccion - 1 + n) % n;
        else if (especial && codigo == KEY_DOWN) seleccion = (seleccion + 1) % n;
        else if (!especial && codigo >= L'1' && codigo < (wint_t)(L'1' + n)) elegida = (int)(codigo - L'1');
        if (elegida != -2) {
            move(fila, 0);
            clrtobot();
            return elegida;
        }
    }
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
    move(LINES - 2, 0);
    clrtoeol();
    mvprintw(LINES - 2, 2, "ENTER: aceptar    ESC: regresar    Ctrl+U: borrar todo");
    curs_set(1);

    while (1) {
        move(fila, columna);
        clrtoeol();
        if (ocultar) for (int i = ancho_en_pantalla(destino); i > 0; i--) addch('*');
        else addstr(destino);
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0);
        if (salida_pedida || es_escape(especial, codigo)) { curs_set(0); return 0; }
        if (es_enter(especial, codigo))                    { curs_set(0); return 1; }
        if (es_borrar(especial, codigo)) borrar_ultimo_caracter(destino);
        else if (!especial && codigo == TECLA_CTRL_U) destino[0] = '\0';
        else if (!especial) agregar_caracter(destino, maximo, codigo);
    }
}

/* Formulario de varios campos. TAB o flechas cambian de campo; ENTER avanza
 * y en el último campo guarda. Devuelve 1 al guardar, 0 con ESC. */
static int capturar_formulario(const char *titulo_formulario, CampoFormulario campos[], int cantidad)
{
    int actual = 0;
    while (1) {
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
        mvprintw(LINES - 2, 2, "TAB/flechas: cambiar campo   ENTER: siguiente (en el último: GUARDAR)   ESC: cancelar");
        move(6 + actual * 2, 6 + ancho_en_pantalla(campos[actual].valor));
        curs_set(1);
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0);
        char *valor = campos[actual].valor;
        if (salida_pedida || es_escape(especial, codigo)) { curs_set(0); return 0; }
        if (es_enter(especial, codigo)) {
            if (actual == cantidad - 1) { curs_set(0); return 1; }
            actual++;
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
}

/* Tabla con desplazamiento: muestra las filas que caben y permite moverse
 * con flechas y RePág/AvPág. */
static void mostrar_lista(const char *titulo_pantalla, const char *encabezado,
                          char filas[][ANCHO_FILA], int total, int empezar_al_final, const char *si_vacia)
{
    const int primera = 5;
    int visibles = LINES - primera - 3;
    if (visibles < 1) visibles = 1;
    int maximo_inicio = total > visibles ? total - visibles : 0;
    int inicio = empezar_al_final ? maximo_inicio : 0;
    char recorte[ANCHO_FILA];

    curs_set(0);
    while (1) {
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
        if (total > visibles)
            mvprintw(LINES - 2, 2, "Mostrando %d-%d de %d   Flechas/RePág/AvPág: moverse   ENTER o ESC: regresar",
                     inicio + 1, ultima, total);
        else
            mvprintw(LINES - 2, 2, "Total: %d   ENTER o ESC: regresar", total);
        attroff(COLOR_PAIR(COLOR_MARCO));
        refresh();

        wint_t codigo;
        int especial = leer_tecla(&codigo, 0);
        if (salida_pedida || es_escape(especial, codigo) || es_enter(especial, codigo)) return;
        if (especial) {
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
 */
static int leer_tecla(wint_t *codigo, int vigilar_servidor)
{
    while (1) {
        int resultado = get_wch(codigo);
        if (resultado == KEY_CODE_YES) return 1;
        if (resultado == OK) return 0;
        /* ERR: se acabó el timeout sin tecla */
        if (vigilar_servidor && conexion_activa && !cliente_servidor_activo()) conexion_activa = 0;
        if (salida_pedida || (vigilar_servidor && !conexion_activa)) {
            *codigo = TECLA_ESC;
            return 0;
        }
    }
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
