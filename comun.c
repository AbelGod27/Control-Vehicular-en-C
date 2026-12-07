/*
 * comun.c
 * -------
 * Catálogos y validaciones compartidas por servidor y cliente.
 * (Las explicaciones de cada función están en comun.h)
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#include "comun.h"

/* ===================== Prototipos internos ===================== */

static int caracter_permitido_en_nombre(wchar_t c);
static int caracter_permitido_en_descripcion(wchar_t c);
static int recorrer_texto_utf8(const char *texto, int (*permitido)(wchar_t),
                               int (*cuenta_como_contenido)(wint_t));
static int etiquetas_dominio_validas(const char *dominio);

/* Lista de errores que se va armando para un formulario. */
typedef struct {
    char texto[TAM_MENSAJE - 32];   /* Deja lugar para el encabezado */
    int cantidad;
} ListaErrores;

static void agregar_error(ListaErrores *lista, const char *campo, const char *formato, ...)
    __attribute__((format(printf, 3, 4)));
static const char *terminar_lista(const ListaErrores *lista);
static int  primer_caracter_invalido(const char *texto, int (*permitido)(wchar_t), char caracter[8]);
static const char *describir_caracter(const char *caracter, char salida[24]);
static int  permitido_en_numero(wchar_t c);
static int  permitido_en_identificador(wchar_t c);
static int  permitido_en_placa(wchar_t c);
static void revisar_identificador(ListaErrores *lista, int tipo, const char *texto);
static void revisar_nombre(ListaErrores *lista, const char *campo, const char *texto);
static void revisar_descripcion(ListaErrores *lista, const char *campo, const char *texto, int obligatorio);
static void revisar_correo(ListaErrores *lista, const char *texto);

/* Aquí queda el texto que devuelven las funciones error_en_*.
 * Es _Thread_local porque el servidor valida en varios hilos a la vez. */
static _Thread_local char errores_encontrados[TAM_MENSAJE];

/* ===================== Catálogos ===================== */

const char *tipos_propietario[NUM_TIPOS_PROPIETARIO] = {
    "ALUMNO", "DOCENTE", "PAAE", "DIRECTIVO", "EGRESADO", "VISITANTE", "PROVEEDOR"
};

/* Los primeros 5 tipos (0 a 4) requieren placa. Ver requiere_placa(). */
const char *tipos_vehiculo[NUM_TIPOS_VEHICULO] = {
    "AUTOMÓVIL", "CAMIONETA", "MOTOCICLETA", "MOTONETA", "CAMIÓN",
    "BICICLETA", "SCOOTER", "OTRO"
};

const char *nombre_tipo_propietario(int tipo)
{
    if (tipo < 0 || tipo >= NUM_TIPOS_PROPIETARIO) return "DESCONOCIDO";
    return tipos_propietario[tipo];
}

const char *nombre_tipo_vehiculo(int tipo)
{
    if (tipo < 0 || tipo >= NUM_TIPOS_VEHICULO) return "DESCONOCIDO";
    return tipos_vehiculo[tipo];
}

/* ===================== Validaciones básicas ===================== */

/* 1 si el texto tiene solo dígitos (y al menos uno). */
int es_numero(const char *texto)
{
    if (texto == NULL || texto[0] == '\0') return 0;
    for (int i = 0; texto[i] != '\0'; i++)
        if (!isdigit((unsigned char)texto[i])) return 0;
    return 1;
}

/* Convierte "123" a 123. Devuelve 0 si no es un número entero válido. */
int convertir_entero(const char *texto, int *resultado)
{
    if (texto == NULL || resultado == NULL || !es_numero(texto)) return 0;
    errno = 0;
    char *final = NULL;
    long valor = strtol(texto, &final, 10);
    if (errno == ERANGE || final == texto || *final != '\0' ||
        valor < INT_MIN || valor > INT_MAX)
        return 0;
    *resultado = (int)valor;
    return 1;
}

/* Nombres y apellidos: letras (con acentos y ñ), espacio, guion y apóstrofo. */
int solo_letras(const char *texto)
{
    if (texto == NULL || strlen(texto) < 2) return 0;
    return recorrer_texto_utf8(texto, caracter_permitido_en_nombre, iswalpha);
}

/* Marca, modelo, color, escuela: letras, números y signos comunes. */
int texto_descriptivo_valido(const char *texto, int permitir_vacio)
{
    if (texto == NULL) return 0;
    if (texto[0] == '\0') return permitir_vacio;
    return recorrer_texto_utf8(texto, caracter_permitido_en_descripcion, iswalnum);
}

/* Boleta / No. de empleado / INE: al menos 3 letras o números. */
int identificador_valido(const char *texto)
{
    if (texto == NULL || strlen(texto) < 3) return 0;
    for (int i = 0; texto[i] != '\0'; i++)
        if (!isalnum((unsigned char)texto[i])) return 0;
    return 1;
}

/* Exactamente 10 dígitos. */
int telefono_valido(const char *texto)
{
    return texto != NULL && strlen(texto) == 10 && es_numero(texto);
}

/* Revisión sencilla de correo: parte_local@dominio.ext */
int correo_valido(const char *texto)
{
    if (texto == NULL || texto[0] == '\0') return 0;

    const char *arroba = strchr(texto, '@');
    if (arroba == NULL || arroba == texto || strchr(arroba + 1, '@') != NULL)
        return 0;

    /* Parte local (antes de @): sin punto al inicio/fin ni ".." */
    size_t longitud_local = (size_t)(arroba - texto);
    if (texto[0] == '.' || texto[longitud_local - 1] == '.') return 0;
    for (size_t i = 0; i < longitud_local; i++) {
        unsigned char c = (unsigned char)texto[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-'))
            return 0;
        if (i > 0 && texto[i] == '.' && texto[i - 1] == '.') return 0;
    }

    /* Dominio (después de @): debe tener un punto y extensión de 2+ letras */
    const char *dominio = arroba + 1;
    const char *ultimo_punto = strrchr(dominio, '.');
    if (ultimo_punto == NULL || ultimo_punto == dominio || strlen(ultimo_punto + 1) < 2)
        return 0;
    return etiquetas_dominio_validas(dominio);
}

/* Placa: 5 o más letras, números o guiones, con al menos una letra o número. */
int placa_valida(const char *texto)
{
    if (texto == NULL || strlen(texto) < 5) return 0;
    int tiene_alfanumerico = 0;
    for (int i = 0; texto[i] != '\0'; i++) {
        unsigned char c = (unsigned char)texto[i];
        if (isalnum(c)) tiene_alfanumerico = 1;
        else if (c != '-') return 0;
    }
    return tiene_alfanumerico;
}

/* AUTOMÓVIL, CAMIONETA, MOTOCICLETA, MOTONETA y CAMIÓN necesitan placa. */
int requiere_placa(int tipo_vehiculo)
{
    return tipo_vehiculo >= 0 && tipo_vehiculo < 5;
}

/* Cuenta: 4 a 31 caracteres; letras, números, punto, guion o guion bajo. */
int nombre_usuario_valido(const char *nombre)
{
    if (nombre == NULL) return 0;
    size_t longitud = strnlen(nombre, TAM_USUARIO);
    if (longitud < 4 || longitud >= TAM_USUARIO) return 0;
    for (size_t i = 0; i < longitud; i++) {
        unsigned char c = (unsigned char)nombre[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) return 0;
    }
    return 1;
}

/* Contraseña: 8+ caracteres con mayúscula, minúscula, número y símbolo. */
int contrasena_cumple_requisitos(const char *clave)
{
    if (clave == NULL) return 0;
    int mayuscula = 0, minuscula = 0, numero = 0, simbolo = 0;
    size_t longitud = strlen(clave);
    if (longitud < 8 || longitud >= TAM_CLAVE) return 0;
    for (size_t i = 0; i < longitud; i++) {
        unsigned char c = (unsigned char)clave[i];
        if (c >= 'A' && c <= 'Z') mayuscula = 1;
        else if (c >= 'a' && c <= 'z') minuscula = 1;
        else if (c >= '0' && c <= '9') numero = 1;
        else if (c >= 33 && c <= 126) simbolo = 1;
    }
    return mayuscula && minuscula && numero && simbolo;
}

/* ===================== Validaciones completas ===================== */

int tipo_usa_boleta(int tipo_propietario)
{
    const char *tipo = nombre_tipo_propietario(tipo_propietario);
    return strcmp(tipo, "ALUMNO") == 0 || strcmp(tipo, "DOCENTE") == 0 || strcmp(tipo, "EGRESADO") == 0;
}

int boleta_valida(const char *texto)
{
    if (texto == NULL || strlen(texto) != 10 || !es_numero(texto) || strncmp(texto, "20", 2) != 0)
        return 0;
    /* Los primeros 4 dígitos son el año de ingreso: no puede ser un año futuro */
    int anio = (texto[0] - '0') * 1000 + (texto[1] - '0') * 100 + (texto[2] - '0') * 10 + (texto[3] - '0');
    time_t ahora = time(NULL);
    struct tm fecha;
    if (ahora == (time_t)-1 || localtime_r(&ahora, &fecha) == NULL) return 1;   /* Sin reloj: no se revisa */
    return anio <= fecha.tm_year + 1900;
}

const char *error_en_propietario(const Propietario *p)
{
    ListaErrores lista = { "", 0 };
    if (p->tipo < 0 || p->tipo >= NUM_TIPOS_PROPIETARIO) agregar_error(&lista, "Tipo", "elige uno de la lista.");
    revisar_identificador(&lista, p->tipo, p->identificador);
    revisar_nombre(&lista, "Nombre", p->nombre);
    revisar_nombre(&lista, "Apellidos", p->apellidos);
    if (p->telefono[0] != '\0') {
        char caracter[8], visible[24];
        if (primer_caracter_invalido(p->telefono, permitido_en_numero, caracter))
            agregar_error(&lista, "Teléfono", "tiene %s; solo lleva números (o déjalo vacío).",
                          describir_caracter(caracter, visible));
        else if (strlen(p->telefono) != 10)
            agregar_error(&lista, "Teléfono", "tiene %zu dígitos y deben ser 10 (o déjalo vacío).", strlen(p->telefono));
    }
    if (p->correo[0] != '\0') revisar_correo(&lista, p->correo);
    revisar_descripcion(&lista, "Escuela o área", p->escuela, 0);
    return terminar_lista(&lista);
}

const char *error_en_vehiculo(const Vehiculo *v)
{
    ListaErrores lista = { "", 0 };
    char caracter[8], visible[24];
    if (v->tipo < 0 || v->tipo >= NUM_TIPOS_VEHICULO) agregar_error(&lista, "Tipo", "elige uno de la lista.");
    if (v->placa[0] == '\0') {
        if (requiere_placa(v->tipo)) agregar_error(&lista, "Placa", "el tipo %s necesita placa.", nombre_tipo_vehiculo(v->tipo));
    } else if (primer_caracter_invalido(v->placa, permitido_en_placa, caracter)) {
        agregar_error(&lista, "Placa", "tiene %s; usa solo letras, números o guiones.", describir_caracter(caracter, visible));
    } else if (strlen(v->placa) < 5) {
        agregar_error(&lista, "Placa", "tiene %zu caracteres y el mínimo es 5.", strlen(v->placa));
    } else if (!placa_valida(v->placa)) {
        agregar_error(&lista, "Placa", "debe tener letras o números, no solo guiones.");
    }
    revisar_descripcion(&lista, "Marca", v->marca, 1);
    revisar_descripcion(&lista, "Modelo", v->modelo, 0);
    if (v->anio != 0 && (v->anio < ANIO_MINIMO || v->anio > ANIO_MAXIMO))
        agregar_error(&lista, "Año", "%d no es válido; debe estar entre %d y %d (o déjalo vacío).",
                      v->anio, ANIO_MINIMO, ANIO_MAXIMO);
    revisar_descripcion(&lista, "Color", v->color, 0);
    return terminar_lista(&lista);
}

const char *error_en_boleta(int tipo, const char *identificador)
{
    ListaErrores lista = { "", 0 };
    if (tipo >= NUM_TIPOS_PROPIETARIO) agregar_error(&lista, "Tipo", "elige uno de la lista.");
    revisar_identificador(&lista, tipo, identificador);
    return terminar_lista(&lista);
}

const char *error_en_contrasena(const char *clave)
{
    ListaErrores lista = { "", 0 };
    int mayuscula = 0, minuscula = 0, numero = 0, simbolo = 0;
    size_t longitud = strlen(clave);
    for (size_t i = 0; i < longitud; i++) {
        unsigned char c = (unsigned char)clave[i];
        if (c >= 'A' && c <= 'Z') mayuscula = 1;
        else if (c >= 'a' && c <= 'z') minuscula = 1;
        else if (c >= '0' && c <= '9') numero = 1;
        else if (c >= 33 && c <= 126) simbolo = 1;
    }
    /* Todo lo que le falta va en una sola línea: "le falta: una mayúscula, un número" */
    char faltan[160] = "";
    const char *partes[4];
    int n = 0;
    if (!mayuscula) partes[n++] = "una mayúscula (A-Z)";
    if (!minuscula) partes[n++] = "una minúscula (a-z)";
    if (!numero)    partes[n++] = "un número (0-9)";
    if (!simbolo)   partes[n++] = "un símbolo (ej. ! # $ % * -)";
    for (int i = 0; i < n; i++) {
        size_t usado = strlen(faltan);
        snprintf(faltan + usado, sizeof(faltan) - usado, "%s%s", i == 0 ? "" : (i == n - 1 ? " y " : ", "), partes[i]);
    }
    if (longitud < 8)
        agregar_error(&lista, "Contraseña", "tiene %zu caracteres y el mínimo es 8.", longitud);
    if (longitud >= TAM_CLAVE)
        agregar_error(&lista, "Contraseña", "es demasiado larga (máximo %d caracteres).", TAM_CLAVE - 1);
    if (n > 0)
        agregar_error(&lista, "Contraseña", "le falta %s.", faltan);
    return terminar_lista(&lista);
}

const char *error_en_nombre_usuario(const char *nombre)
{
    ListaErrores lista = { "", 0 };
    size_t longitud = strlen(nombre);
    for (size_t i = 0; i < longitud && lista.cantidad == 0; i++) {
        unsigned char c = (unsigned char)nombre[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) {
            char caracter[8] = { (char)c, '\0' }, visible[24];
            agregar_error(&lista, "Nombre de usuario", "tiene %s; usa letras, números, punto, guion o guion bajo.",
                          c >= 128 ? "una letra con acento o un carácter especial" : describir_caracter(caracter, visible));
        }
    }
    if (longitud < 4) agregar_error(&lista, "Nombre de usuario", "tiene %zu caracteres y el mínimo es 4.", longitud);
    if (longitud >= TAM_USUARIO) agregar_error(&lista, "Nombre de usuario", "tiene %zu caracteres y el máximo es %d.", longitud, TAM_USUARIO - 1);
    return terminar_lista(&lista);
}

/* Inicio de sesión: solo revisa el formato (campo vacío, caracteres que
 * ninguna cuenta puede tener). No dice si la cuenta existe ni si la
 * contraseña es correcta: eso lo responde el servidor con un mensaje común. */
const char *error_en_inicio_sesion(const char *usuario, const char *clave)
{
    ListaErrores lista = { "", 0 };
    size_t longitud = strlen(usuario);
    int caracter_malo = 0;
    for (size_t i = 0; i < longitud && !caracter_malo; i++) {
        unsigned char c = (unsigned char)usuario[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) {
            char caracter[8] = { (char)c, '\0' }, visible[24];
            caracter_malo = 1;
            agregar_error(&lista, "Boleta o usuario", "tiene %s; las boletas e identificadores llevan solo letras y "
                          "números, y los usuarios de administrador además punto, guion o guion bajo.",
                          c >= 128 ? "una letra con acento o un carácter especial" : describir_caracter(caracter, visible));
        }
    }
    if (longitud == 0)
        agregar_error(&lista, "Boleta o usuario", "está vacío; escribe tu boleta / No. de empleado / INE "
                      "(o tu nombre de usuario si eres administrador).");
    else if (longitud < 3)
        agregar_error(&lista, "Boleta o usuario", "tiene %zu caracteres y ninguna cuenta tiene menos de 3.", longitud);
    if (clave[0] == '\0')
        agregar_error(&lista, "Contraseña", "está vacía; escribe la contraseña de tu cuenta.");
    return terminar_lista(&lista);
}

const char *error_en_token(const char *escrito)
{
    ListaErrores lista = { "", 0 };
    int letras = 0;
    for (const char *c = escrito; *c != '\0'; c++) {
        if (*c == '-' || *c == ' ') continue;
        letras++;
        char letra = (char)toupper((unsigned char)*c);
        if (lista.cantidad == 0 && strchr(alfabeto_token, letra) == NULL) {
            char caracter[8] = { *c, '\0' }, visible[24];
            if (strchr("0O1IL", letra) != NULL)
                agregar_error(&lista, "Token", "tiene %s; el token no usa 0, O, 1, I ni L para no confundirlos.",
                              describir_caracter(caracter, visible));
            else
                agregar_error(&lista, "Token", "tiene %s; solo lleva letras y números.",
                              (unsigned char)*c >= 128 ? "un carácter especial" : describir_caracter(caracter, visible));
        }
    }
    if (letras != LONGITUD_TOKEN)
        agregar_error(&lista, "Token", "tiene %d caracteres y deben ser %d (el guion no cuenta).", letras, LONGITUD_TOKEN);
    return terminar_lista(&lista);
}

/* ===================== Seguridad de textos ===================== */

void terminar_texto(char *texto, size_t capacidad)
{
    if (texto != NULL && capacidad > 0) texto[capacidad - 1] = '\0';
}

void terminar_textos_propietario(Propietario *p)
{
    terminar_texto(p->identificador, sizeof(p->identificador));
    terminar_texto(p->nombre, sizeof(p->nombre));
    terminar_texto(p->apellidos, sizeof(p->apellidos));
    terminar_texto(p->telefono, sizeof(p->telefono));
    terminar_texto(p->correo, sizeof(p->correo));
    terminar_texto(p->escuela, sizeof(p->escuela));
}

void terminar_textos_vehiculo(Vehiculo *v)
{
    terminar_texto(v->placa, sizeof(v->placa));
    terminar_texto(v->marca, sizeof(v->marca));
    terminar_texto(v->modelo, sizeof(v->modelo));
    terminar_texto(v->color, sizeof(v->color));
}

void convertir_mayusculas(char *texto)
{
    for (int i = 0; texto[i] != '\0'; i++)
        texto[i] = (char)toupper((unsigned char)texto[i]);
}

/* ===================== Funciones internas ===================== */

static int caracter_permitido_en_nombre(wchar_t c)
{
    return iswalpha((wint_t)c) || c == L' ' || c == L'-' || c == L'\'' ||
           c == (wchar_t)0x2019;   /* apóstrofo tipográfico ’ */
}

static int caracter_permitido_en_descripcion(wchar_t c)
{
    return iswalnum((wint_t)c) || c == L' ' || c == L'-' || c == L'.' ||
           c == L'/' || c == L'\'' || c == (wchar_t)0x2019 || c == L'&' ||
           c == L'(' || c == L')' || c == L'#';
}

/*
 * Recorre un texto UTF-8 carácter por carácter (así funcionan acentos y ñ).
 * Devuelve 1 si todos los caracteres son "permitidos" y al menos uno
 * "cuenta como contenido" (por ejemplo, una letra).
 */
static int recorrer_texto_utf8(const char *texto, int (*permitido)(wchar_t),
                               int (*cuenta_como_contenido)(wint_t))
{
    mbstate_t estado;
    memset(&estado, 0, sizeof(estado));
    int tiene_contenido = 0;

    while (*texto != '\0') {
        wchar_t caracter;
        size_t bytes = mbrtowc(&caracter, texto, MB_CUR_MAX, &estado);
        if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0) return 0;
        if (!permitido(caracter)) return 0;
        if (cuenta_como_contenido((wint_t)caracter)) tiene_contenido = 1;
        texto += bytes;
    }
    return tiene_contenido;
}

/* Cada parte del dominio (separada por puntos) no puede estar vacía
 * ni empezar/terminar con guion. */
static int etiquetas_dominio_validas(const char *dominio)
{
    const char *inicio = dominio;
    int valido = 1, terminado = 0;
    for (const char *p = dominio; valido && !terminado; p++) {
        if (*p == '.' || *p == '\0') {
            if (p == inicio || inicio[0] == '-' || p[-1] == '-') valido = 0;
            terminado = *p == '\0';
            inicio = p + 1;
        } else if (!(isalnum((unsigned char)*p) || *p == '-')) {
            valido = 0;
        }
    }
    return valido;
}

/* ===================== Mensajes de error detallados ===================== */

/* Agrega una línea "- Campo: motivo" a la lista. */
static void agregar_error(ListaErrores *lista, const char *campo, const char *formato, ...)
{
    char motivo[160];
    va_list argumentos;
    va_start(argumentos, formato);
    vsnprintf(motivo, sizeof(motivo), formato, argumentos);
    va_end(argumentos);
    size_t usado = strlen(lista->texto);
    if (usado < sizeof(lista->texto))
        snprintf(lista->texto + usado, sizeof(lista->texto) - usado, "\n- %s: %s", campo, motivo);
    lista->cantidad++;
}

/* NULL si no hubo errores; si no, el texto completo con un encabezado. */
static const char *terminar_lista(const ListaErrores *lista)
{
    if (lista->cantidad == 0) return NULL;
    if (lista->cantidad == 1)
        snprintf(errores_encontrados, sizeof(errores_encontrados), "Corrige este dato:%s", lista->texto);
    else
        snprintf(errores_encontrados, sizeof(errores_encontrados), "Corrige estos %d datos:%s",
                 lista->cantidad, lista->texto);
    return errores_encontrados;
}

/* Busca el primer carácter que no está permitido y copia sus bytes en
 * "caracter". Devuelve 1 si encontró uno (o si el texto no es UTF-8 válido). */
static int primer_caracter_invalido(const char *texto, int (*permitido)(wchar_t), char caracter[8])
{
    mbstate_t estado;
    memset(&estado, 0, sizeof(estado));
    caracter[0] = '\0';
    int encontrado = 0;
    while (*texto != '\0' && !encontrado) {
        wchar_t c;
        size_t bytes = mbrtowc(&c, texto, MB_CUR_MAX, &estado);
        if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0) {
            snprintf(caracter, 8, "?");
            encontrado = 1;
        } else if (!permitido(c)) {
            memcpy(caracter, texto, bytes < 7 ? bytes : 7);
            caracter[bytes < 7 ? bytes : 7] = '\0';
            encontrado = 1;
        } else {
            texto += bytes;
        }
    }
    return encontrado;
}

/* "un espacio" o el carácter entre comillas, para que se vea en el mensaje. */
static const char *describir_caracter(const char *caracter, char salida[24])
{
    if (strcmp(caracter, " ") == 0) return "un espacio";
    if (strcmp(caracter, "\t") == 0) return "un tabulador";
    snprintf(salida, 24, "\"%s\"", caracter);
    return salida;
}

static int permitido_en_numero(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

static int permitido_en_identificador(wchar_t c)
{
    return c < 128 && isalnum((int)c);
}

static int permitido_en_placa(wchar_t c)
{
    return c < 128 && (isalnum((int)c) || c == L'-');
}

/* Boleta (ALUMNO, DOCENTE, EGRESADO) o identificador (los demás tipos).
 * Con tipo < 0 solo se revisan las reglas generales del identificador. */
static void revisar_identificador(ListaErrores *lista, int tipo, const char *texto)
{
    char caracter[8], visible[24];
    size_t largo = strlen(texto);
    if (tipo >= 0 && tipo_usa_boleta(tipo)) {
        const char *campo = "Boleta / No. de empleado";
        if (largo == 0) {
            agregar_error(lista, campo, "está vacía; escribe tus 10 dígitos (ej. 2023630145).");
        } else if (primer_caracter_invalido(texto, permitido_en_numero, caracter)) {
            agregar_error(lista, campo, "tiene %s; solo lleva números (ej. 2023630145).", describir_caracter(caracter, visible));
        } else if (largo != 10) {
            agregar_error(lista, campo, "tiene %zu dígitos y deben ser 10 (ej. 2023630145).", largo);
        } else if (strncmp(texto, "20", 2) != 0) {
            agregar_error(lista, campo, "debe empezar con 20: los 4 primeros dígitos son tu año de ingreso.");
        } else if (!boleta_valida(texto)) {
            agregar_error(lista, campo, "empieza con %.4s, pero ese año todavía no llega (son tu año de ingreso).", texto);
        }
        return;
    }
    const char *campo = "No. de empleado / INE";
    if (largo == 0)
        agregar_error(lista, campo, "está vacío.");
    else if (primer_caracter_invalido(texto, permitido_en_identificador, caracter))
        agregar_error(lista, campo, "tiene %s; usa solo letras y números, sin espacios.", describir_caracter(caracter, visible));
    else if (largo < 3)
        agregar_error(lista, campo, "tiene %zu caracteres y el mínimo es 3.", largo);
}

static void revisar_nombre(ListaErrores *lista, const char *campo, const char *texto)
{
    char caracter[8], visible[24];
    if (texto[0] == '\0')
        agregar_error(lista, campo, "es obligatorio.");
    else if (primer_caracter_invalido(texto, caracter_permitido_en_nombre, caracter))
        agregar_error(lista, campo, "tiene %s; usa solo letras, espacios, guion o apóstrofo.", describir_caracter(caracter, visible));
    else if (!solo_letras(texto))
        agregar_error(lista, campo, "debe tener al menos 2 letras.");
}

static void revisar_descripcion(ListaErrores *lista, const char *campo, const char *texto, int obligatorio)
{
    char caracter[8], visible[24];
    if (texto[0] == '\0') {
        if (obligatorio) agregar_error(lista, campo, "es obligatoria.");
    } else if (primer_caracter_invalido(texto, caracter_permitido_en_descripcion, caracter)) {
        agregar_error(lista, campo, "tiene %s; se permiten letras, números, espacio y - . / ' & ( ) #",
                      describir_caracter(caracter, visible));
    } else if (!texto_descriptivo_valido(texto, 0)) {
        agregar_error(lista, campo, "debe tener letras o números, no solo signos.");
    }
}

/* Dice QUÉ le falta al correo (las mismas reglas que correo_valido). */
static void revisar_correo(ListaErrores *lista, const char *texto)
{
    const char *campo = "Correo";
    const char *ejemplo = " (ej. nombre@ipn.mx, o déjalo vacío)";
    const char *arroba = strchr(texto, '@');
    if (arroba == NULL) { agregar_error(lista, campo, "le falta la @%s.", ejemplo); return; }
    if (strchr(arroba + 1, '@') != NULL) { agregar_error(lista, campo, "tiene más de una @%s.", ejemplo); return; }
    if (arroba == texto) { agregar_error(lista, campo, "falta el nombre antes de la @%s.", ejemplo); return; }
    for (const char *c = texto; c < arroba; c++) {
        unsigned char letra = (unsigned char)*c;
        if (!(isalnum(letra) || letra == '.' || letra == '_' || letra == '%' || letra == '+' || letra == '-')) {
            char caracter[8] = { (char)letra, '\0' }, visible[24];
            agregar_error(lista, campo, "antes de la @ tiene %s; no se permite.",
                          letra >= 128 ? "una letra con acento o un carácter especial" : describir_caracter(caracter, visible));
            return;
        }
    }
    if (texto[0] == '.' || arroba[-1] == '.' || strstr(texto, "..") != NULL) {
        agregar_error(lista, campo, "no puede tener un punto al inicio, junto a la @ ni dos puntos seguidos.");
        return;
    }
    const char *dominio = arroba + 1;
    const char *ultimo_punto = strrchr(dominio, '.');
    if (*dominio == '\0') { agregar_error(lista, campo, "falta el dominio después de la @%s.", ejemplo); return; }
    if (ultimo_punto == NULL) { agregar_error(lista, campo, "después de la @ falta el punto del dominio%s.", ejemplo); return; }
    if (strlen(ultimo_punto + 1) < 2) { agregar_error(lista, campo, "la terminación después del último punto debe tener 2 o más letras (ej. .mx)."); return; }
    if (!correo_valido(texto))
        agregar_error(lista, campo, "el dominio después de la @ solo puede tener letras, números, puntos y guiones.");
}

/* ===================== Token de activación ===================== */

const char alfabeto_token[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";

int normalizar_token(const char *entrada, char salida[TAM_TOKEN])
{
    int n = 0;
    salida[0] = '\0';
    for (const char *c = entrada; *c; c++) {
        if (*c == '-' || *c == ' ') continue;
        char letra = (*c >= 'a' && *c <= 'z') ? (char)(*c - 'a' + 'A') : *c;
        if (n >= LONGITUD_TOKEN || strchr(alfabeto_token, letra) == NULL) {
            salida[0] = '\0';
            return 0;
        }
        salida[n++] = letra;
    }
    salida[n] = '\0';
    if (n != LONGITUD_TOKEN) salida[0] = '\0';
    return n == LONGITUD_TOKEN;
}

void formatear_token(const char *token, char salida[TAM_TOKEN_VISIBLE])
{
    if (strnlen(token, TAM_TOKEN) != LONGITUD_TOKEN) salida[0] = '\0';
    else snprintf(salida, TAM_TOKEN_VISIBLE, "%.4s-%.4s", token, token + 4);
}
