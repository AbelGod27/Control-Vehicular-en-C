/*
 * comun.h
 * -------
 * Datos y funciones que usan TANTO el servidor COMO el cliente:
 *   1. Tamaños máximos de los textos.
 *   2. Estructuras de datos (Usuario, Propietario, Vehiculo).
 *   3. Catálogos (tipos de propietario y de vehículo).
 *   4. Validaciones de datos capturados.
 *
 * Al tener las validaciones aquí, el cliente y el servidor revisan
 * los datos con exactamente las mismas reglas y los mismos mensajes.
 */
#ifndef COMUN_H
#define COMUN_H

#include <stddef.h>

/* ===================== 1. Tamaños máximos ===================== */

#define MAX_REGISTROS 200        /* Máximo de registros por archivo */

/* Cada tamaño incluye el '\0' final, por eso son "uno más". */
#define TAM_IDENT     21         /* Boleta / No. de empleado / INE */
#define TAM_NOMBRE    61
#define TAM_TELEFONO  11         /* 10 dígitos */
#define TAM_CORREO    81
#define TAM_ESCUELA   61
#define TAM_PLACA     11
#define TAM_MARCA     31
#define TAM_MODELO    31
#define TAM_COLOR     21
#define TAM_USUARIO   32         /* Nombre de cuenta */
#define TAM_CLAVE     64         /* Contraseña en texto (solo viaja, nunca se guarda) */
#define TAM_HASH      128        /* Contraseña protegida con crypt() */
#define TAM_MENSAJE   1024       /* Mensaje de respuesta del servidor (puede listar varios errores) */
#define LONGITUD_TOKEN 8         /* Caracteres del token para activar una cuenta */
#define TAM_TOKEN     (LONGITUD_TOKEN + 1)
#define TAM_TOKEN_VISIBLE (LONGITUD_TOKEN + 2)   /* Con guion en medio: "K7QM-4XPA" */

#define ANIO_MINIMO   1900
#define ANIO_MAXIMO   2100

/* ===================== 2. Estructuras ===================== */

/* Estado de una cuenta. Las cuentas que alguien crea sin sesión quedan
 * PENDIENTES hasta que el administrador las activa con su token. */
#define CUENTA_ACTIVA    0
#define CUENTA_PENDIENTE 1

/* Cuenta para iniciar sesión. */
typedef struct {
    char nombre[TAM_USUARIO];
    char clave_hash[TAM_HASH];   /* Nunca la contraseña en texto */
    int rol;                     /* ROL_USUARIO o ROL_ADMIN (memoria.h) */
    int id_propietario;          /* 0 si es administrador */
    int estado;                  /* CUENTA_ACTIVA o CUENTA_PENDIENTE */
    char token[TAM_TOKEN];       /* Solo en cuentas pendientes; vacío si está activa */
} Usuario;

/* Persona dueña de uno o más vehículos. */
typedef struct {
    int id;                      /* Se asigna automáticamente: 1, 2, 3... */
    int tipo;                    /* Índice en tipos_propietario[] */
    char identificador[TAM_IDENT];
    char nombre[TAM_NOMBRE];
    char apellidos[TAM_NOMBRE];
    char telefono[TAM_TELEFONO]; /* Opcional */
    char correo[TAM_CORREO];     /* Opcional */
    char escuela[TAM_ESCUELA];   /* Opcional */
} Propietario;

typedef struct {
    int id;                      /* Se asigna automáticamente */
    int tipo;                    /* Índice en tipos_vehiculo[] */
    char placa[TAM_PLACA];       /* Si no tiene placa se genera IPN-0001 */
    char marca[TAM_MARCA];
    char modelo[TAM_MODELO];     /* Opcional */
    int anio;                    /* 0 = no aplica */
    char color[TAM_COLOR];       /* Opcional */
    int id_propietario;          /* id del Propietario dueño */
} Vehiculo;

/* ===================== 3. Catálogos ===================== */

#define NUM_TIPOS_PROPIETARIO 7
#define NUM_TIPOS_VEHICULO    8

extern const char *tipos_propietario[NUM_TIPOS_PROPIETARIO];
extern const char *tipos_vehiculo[NUM_TIPOS_VEHICULO];

/* Devuelve el nombre del tipo o "DESCONOCIDO" si el número no es válido. */
const char *nombre_tipo_propietario(int tipo);
const char *nombre_tipo_vehiculo(int tipo);

/* ===================== 4. Validaciones ===================== */

/* --- Validaciones básicas: devuelven 1 si el texto es válido, 0 si no --- */
int es_numero(const char *texto);
int convertir_entero(const char *texto, int *resultado);
int solo_letras(const char *texto);
int texto_descriptivo_valido(const char *texto, int permitir_vacio);
int identificador_valido(const char *texto);
/* ALUMNO, DOCENTE y EGRESADO se identifican con boleta / No. de empleado. */
int tipo_usa_boleta(int tipo_propietario);
/* Boleta: exactamente 10 dígitos que empiezan con "20"; los primeros 4 son
 * el año de ingreso y no pueden ser un año futuro. */
int boleta_valida(const char *texto);
int telefono_valido(const char *texto);
int correo_valido(const char *texto);
int placa_valida(const char *texto);
int requiere_placa(int tipo_vehiculo);
int nombre_usuario_valido(const char *nombre);
int contrasena_cumple_requisitos(const char *clave);

/* --- Validaciones completas: devuelven NULL si todo está bien, o un texto
 *     con TODOS los errores, uno por línea, diciendo qué está mal:
 *         Corrige estos 2 datos:
 *         - Boleta / No. de empleado: tiene 9 dígitos y deben ser 10 (ej. 2023630145).
 *         - Correo: le falta la @ (ej. nombre@ipn.mx, o déjalo vacío).
 *     El texto se reemplaza en la siguiente llamada del mismo hilo. --- */
const char *error_en_propietario(const Propietario *p);
const char *error_en_vehiculo(const Vehiculo *v);
const char *error_en_boleta(int tipo_propietario, const char *identificador);   /* tipo < 0: sin reglas de boleta */
const char *error_en_contrasena(const char *clave);
const char *error_en_nombre_usuario(const char *nombre);
const char *error_en_token(const char *escrito);
const char *error_en_inicio_sesion(const char *usuario, const char *clave);   /* Solo formato */

/* --- Seguridad: pone '\0' al final de cada texto de la estructura.
 *     El servidor lo usa con los datos que llegan del cliente por si
 *     algún texto viene sin terminar. --- */
void terminar_textos_propietario(Propietario *p);
void terminar_textos_vehiculo(Vehiculo *v);
void terminar_texto(char *texto, size_t capacidad);

/* --- Token de activación de cuentas --- */
/* Letras y números permitidos (sin 0/O ni 1/I/L para no confundirlos). */
extern const char alfabeto_token[];
/* Acepta lo que escribe una persona ("k7qm-4xpa", "K7QM 4XPA"...) y deja
 * en salida los 8 caracteres en mayúsculas. Devuelve 1 si es válido. */
int normalizar_token(const char *entrada, char salida[TAM_TOKEN]);
/* "K7QM4XPA" -> "K7QM-4XPA" (más fácil de leer y dictar). */
void formatear_token(const char *token, char salida[TAM_TOKEN_VISIBLE]);

/* Convierte un texto a mayúsculas (solo letras ASCII). */
void convertir_mayusculas(char *texto);

#endif
