/*
 * comun.c
 * -------
 * Catálogos y validaciones compartidas por servidor y cliente.
 * (Las explicaciones de cada función están en comun.h)
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include "comun.h"

/* ===================== Prototipos internos ===================== */

static int caracter_permitido_en_nombre(wchar_t c);
static int caracter_permitido_en_descripcion(wchar_t c);
static int recorrer_texto_utf8(const char *texto, int (*permitido)(wchar_t),
                               int (*cuenta_como_contenido)(wint_t));
static int etiquetas_dominio_validas(const char *dominio);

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

const char *error_en_propietario(const Propietario *p)
{
    if (p->tipo < 0 || p->tipo >= NUM_TIPOS_PROPIETARIO)
        return "Tipo de propietario no válido.";
    if (!identificador_valido(p->identificador))
        return "Identificador: escribe al menos 3 letras o números, sin espacios.";
    if (!solo_letras(p->nombre))
        return "Nombre: usa solo letras (mínimo 2).";
    if (!solo_letras(p->apellidos))
        return "Apellidos: usa solo letras (mínimo 2).";
    if (p->telefono[0] != '\0' && !telefono_valido(p->telefono))
        return "Teléfono: deben ser 10 dígitos, o déjalo vacío.";
    if (p->correo[0] != '\0' && !correo_valido(p->correo))
        return "Correo: formato no válido (ejemplo: nombre@ipn.mx), o déjalo vacío.";
    if (!texto_descriptivo_valido(p->escuela, 1))
        return "Escuela o área: contiene caracteres no permitidos.";
    return NULL;
}

const char *error_en_vehiculo(const Vehiculo *v)
{
    if (v->tipo < 0 || v->tipo >= NUM_TIPOS_VEHICULO)
        return "Tipo de vehículo no válido.";
    if (v->placa[0] == '\0' && requiere_placa(v->tipo))
        return "Placa: este tipo de vehículo necesita placa.";
    if (v->placa[0] != '\0' && !placa_valida(v->placa))
        return "Placa: usa 5 a 10 letras, números o guiones.";
    if (!texto_descriptivo_valido(v->marca, 0))
        return "Marca: es obligatoria y no debe tener símbolos raros.";
    if (!texto_descriptivo_valido(v->modelo, 1))
        return "Modelo: contiene caracteres no permitidos.";
    if (v->anio != 0 && (v->anio < ANIO_MINIMO || v->anio > ANIO_MAXIMO))
        return "Año: debe estar entre 1900 y 2100, o déjalo vacío.";
    if (!texto_descriptivo_valido(v->color, 1))
        return "Color: contiene caracteres no permitidos.";
    return NULL;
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
    for (const char *p = dominio; ; p++) {
        if (*p == '.' || *p == '\0') {
            if (p == inicio || inicio[0] == '-' || p[-1] == '-') return 0;
            if (*p == '\0') return 1;
            inicio = p + 1;
            continue;
        }
        if (!(isalnum((unsigned char)*p) || *p == '-')) return 0;
    }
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
