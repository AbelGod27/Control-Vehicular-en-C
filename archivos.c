/*
 * archivos.c
 * ----------
 * Archivos de texto del sistema (ver reglas en archivos.h).
 *
 * FORMATO: una línea por registro y los campos separados por '|'.
 * La primera línea empieza con '#' y dice qué es cada columna. Por ejemplo,
 * propietarios.txt:
 *
 *     # id|tipo|identificador|nombre|apellidos|telefono|correo|escuela
 *     1|0|2023630145|José|Muñoz Pérez|5512345678|jose@ipn.mx|ESCOM
 *
 * Si un texto trae '|', '\' o un salto de línea se guarda como \|, \\ o \n,
 * así nunca se confunde con la separación entre campos.
 *
 * Contenido:
 *   1. Funciones genéricas (sirven para cualquier tipo de registro)
 *   2. Propietarios
 *   3. Vehículos
 *   4. Usuarios
 *   5. Movimientos
 *   6. Conversión de los .dat binarios de versiones anteriores
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "archivos.h"

#define MAX_CAMPOS 10       /* Ningún registro tiene más columnas */
#define TAM_LINEA  1024     /* Ningún registro válido ocupa más */

/* Cómo se escribe y se lee cada tipo de registro. */
typedef struct {
    const char *archivo;
    const char *encabezado;                                /* Primera línea */
    size_t tam_registro;
    void (*escribir)(FILE *f, const void *registro);       /* Escribe UNA línea */
    int  (*leer)(char *campos[], int cantidad, void *registro);   /* 1 = válido */
} FormatoArchivo;

/* ===================== Prototipos internos ===================== */

static int  recorrer_archivo(const FormatoArchivo *formato, void *registro,
                             int (*recibir)(const void *registro, void *contexto), void *contexto);
static int  leer_archivo(const FormatoArchivo *formato, void *lista);
static int  guardar_en_lista(const void *registro, void *contexto);
static int  agregar_linea(const FormatoArchivo *formato, const void *registro);
static int  escribir_archivo(const FormatoArchivo *formato, const void *lista, size_t cantidad);
static int  separar_campos(char *linea, char *campos[], int maximo);
static void escribir_texto(FILE *f, const char *texto, size_t capacidad, int ultimo);
static void escribir_numero(FILE *f, int numero, int ultimo);
static int  copiar_campo(char *destino, size_t capacidad, const char *origen);
static int  usuario_tiene_formato_valido(const Usuario *u);

static void escribir_propietario(FILE *f, const void *registro);
static int  leer_propietario(char *campos[], int cantidad, void *registro);
static void escribir_vehiculo(FILE *f, const void *registro);
static int  leer_vehiculo(char *campos[], int cantidad, void *registro);
static void escribir_usuario(FILE *f, const void *registro);
static int  leer_usuario(char *campos[], int cantidad, void *registro);
static void escribir_movimiento(FILE *f, const void *registro);
static int  leer_movimiento(char *campos[], int cantidad, void *registro);

static const FormatoArchivo formato_propietarios = {
    ARCHIVO_PROPIETARIOS, "# id|tipo|identificador|nombre|apellidos|telefono|correo|escuela",
    sizeof(Propietario), escribir_propietario, leer_propietario
};
static const FormatoArchivo formato_vehiculos = {
    ARCHIVO_VEHICULOS, "# id|tipo|placa|marca|modelo|anio|color|id_propietario",
    sizeof(Vehiculo), escribir_vehiculo, leer_vehiculo
};
static const FormatoArchivo formato_usuarios = {
    ARCHIVO_USUARIOS, "# nombre|rol|id_propietario|estado|token|clave_hash",
    sizeof(Usuario), escribir_usuario, leer_usuario
};
static const FormatoArchivo formato_movimientos = {
    ARCHIVO_MOVIMIENTOS, "# id|id_vehiculo|tipo|placa|usuario|fecha",
    sizeof(Movimiento), escribir_movimiento, leer_movimiento
};

/* ===================== 1. Funciones genéricas ===================== */

/* Lee el archivo línea por línea y entrega cada registro válido a "recibir"
 * (que devuelve 0 para detenerse con error). "registro" es un espacio del
 * tamaño de un registro. Devuelve cuántos registros hay, 0 si el archivo no
 * existe, -1 si está dañado. No tiene límite de líneas. */
static int recorrer_archivo(const FormatoArchivo *formato, void *registro,
                            int (*recibir)(const void *registro, void *contexto), void *contexto)
{
    FILE *f = fopen(formato->archivo, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    (void)fchmod(fileno(f), S_IRUSR | S_IWUSR);

    char linea[TAM_LINEA];
    int total = 0, valido = 1;
    while (valido && fgets(linea, sizeof(linea), f) != NULL) {
        size_t largo = strlen(linea);
        if (largo > 0 && linea[largo - 1] == '\n') linea[--largo] = '\0';
        else if (!feof(f)) { valido = 0; continue; }          /* Línea demasiado larga */
        if (largo > 0 && linea[largo - 1] == '\r') linea[--largo] = '\0';   /* Editado en Windows */
        if (largo == 0 || linea[0] == '#') continue;          /* Vacía o comentario */

        char *campos[MAX_CAMPOS];
        int cantidad = separar_campos(linea, campos, MAX_CAMPOS);
        memset(registro, 0, formato->tam_registro);
        if (cantidad < 0 || !formato->leer(campos, cantidad, registro) || !recibir(registro, contexto))
            valido = 0;
        else
            total++;
    }
    if (ferror(f)) valido = 0;
    if (fclose(f) != 0) valido = 0;
    return valido ? total : -1;
}

/* Para leer_archivo: copia el registro al final de la lista. */
typedef struct {
    char *lista;
    size_t tam_registro;
    int guardados;
} ListaDestino;

static int guardar_en_lista(const void *registro, void *contexto)
{
    ListaDestino *destino = contexto;
    if (destino->guardados >= MAX_REGISTROS) return 0;   /* Más registros de los que caben */
    memcpy(destino->lista + (size_t)destino->guardados * destino->tam_registro, registro, destino->tam_registro);
    destino->guardados++;
    return 1;
}

/* Lee todos los registros de un archivo (máximo MAX_REGISTROS).
 * Devuelve cuántos leyó, 0 si el archivo no existe, -1 si está dañado. */
static int leer_archivo(const FormatoArchivo *formato, void *lista)
{
    union { Propietario p; Vehiculo v; Usuario u; Movimiento m; } registro;
    ListaDestino destino = { lista, formato->tam_registro, 0 };
    if (formato->tam_registro > sizeof(registro)) return -1;
    return recorrer_archivo(formato, &registro, guardar_en_lista, &destino);
}

/* Agrega un registro al final del archivo (lo crea con su encabezado si no existe). */
static int agregar_linea(const FormatoArchivo *formato, const void *registro)
{
    FILE *f = fopen(formato->archivo, "a");
    if (!f) return -1;
    (void)fchmod(fileno(f), S_IRUSR | S_IWUSR);
    if (fseek(f, 0, SEEK_END) == 0 && ftell(f) == 0) fprintf(f, "%s\n", formato->encabezado);
    formato->escribir(f, registro);
    int escrito = !ferror(f);
    int cerrado = fclose(f) == 0;
    return (escrito && cerrado) ? 0 : -1;
}

/* Reescribe el archivo completo de forma segura: primero escribe un archivo
 * temporal y luego lo renombra. Así, si algo falla, el original no se pierde. */
static int escribir_archivo(const FormatoArchivo *formato, const void *lista, size_t cantidad)
{
    char temporal[128];
    if (snprintf(temporal, sizeof(temporal), "%s.tmp", formato->archivo) >= (int)sizeof(temporal)) return -1;
    FILE *f = fopen(temporal, "w");
    if (!f) return -1;
    fprintf(f, "%s\n", formato->encabezado);
    for (size_t i = 0; i < cantidad; i++)
        formato->escribir(f, (const char *)lista + i * formato->tam_registro);
    int escrito = !ferror(f);
    int cerrado = fclose(f) == 0;
    if (!escrito || !cerrado || rename(temporal, formato->archivo) != 0) {
        remove(temporal);
        return -1;
    }
    (void)chmod(formato->archivo, S_IRUSR | S_IWUSR);
    return 0;
}

/* Parte una línea en campos separados por '|' y quita las secuencias \| \\ \n \r.
 * Modifica la línea. Devuelve cuántos campos hay, o -1 si la línea no es válida. */
static int separar_campos(char *linea, char *campos[], int maximo)
{
    char *leido = linea, *escrito = linea;
    int cantidad = 0;
    campos[cantidad++] = escrito;
    while (*leido != '\0') {
        if (*leido == '\\') {
            leido++;
            if (*leido == 'n') *escrito++ = '\n';
            else if (*leido == 'r') *escrito++ = '\r';
            else if (*leido == '\\' || *leido == '|') *escrito++ = *leido;
            else return -1;                                   /* Secuencia desconocida */
            leido++;
        } else if (*leido == '|') {
            *escrito++ = '\0';
            leido++;
            if (cantidad >= maximo) return -1;
            campos[cantidad++] = escrito;
        } else {
            *escrito++ = *leido++;
        }
    }
    *escrito = '\0';
    return cantidad;
}

/* Escribe un texto (protegiendo '|', '\' y saltos de línea) y luego '|' o el fin de línea. */
static void escribir_texto(FILE *f, const char *texto, size_t capacidad, int ultimo)
{
    size_t largo = strnlen(texto, capacidad);
    for (size_t i = 0; i < largo; i++) {
        char c = texto[i];
        if (c == '\\' || c == '|') { fputc('\\', f); fputc(c, f); }
        else if (c == '\n') fputs("\\n", f);
        else if (c == '\r') fputs("\\r", f);
        else fputc(c, f);
    }
    fputc(ultimo ? '\n' : '|', f);
}

static void escribir_numero(FILE *f, int numero, int ultimo)
{
    fprintf(f, "%d%c", numero, ultimo ? '\n' : '|');
}

/* Copia un campo leído. Devuelve 0 si no cabe (el archivo está dañado). */
static int copiar_campo(char *destino, size_t capacidad, const char *origen)
{
    if (strlen(origen) >= capacidad) return 0;
    memcpy(destino, origen, strlen(origen) + 1);
    return 1;
}

/* Atajos para que cada función de escritura/lectura sea una lista de campos. */
#define TEXTO(f, campo, ultimo)  escribir_texto((f), (campo), sizeof(campo), (ultimo))
#define COPIAR(destino, origen)  copiar_campo((destino), sizeof(destino), (origen))

/* ===================== 2. Propietarios ===================== */

static void escribir_propietario(FILE *f, const void *registro)
{
    const Propietario *p = registro;
    escribir_numero(f, p->id, 0);
    escribir_numero(f, p->tipo, 0);
    TEXTO(f, p->identificador, 0);
    TEXTO(f, p->nombre, 0);
    TEXTO(f, p->apellidos, 0);
    TEXTO(f, p->telefono, 0);
    TEXTO(f, p->correo, 0);
    TEXTO(f, p->escuela, 1);
}

static int leer_propietario(char *campos[], int cantidad, void *registro)
{
    Propietario *p = registro;
    return cantidad == 8 &&
           convertir_entero(campos[0], &p->id) && convertir_entero(campos[1], &p->tipo) &&
           COPIAR(p->identificador, campos[2]) && COPIAR(p->nombre, campos[3]) &&
           COPIAR(p->apellidos, campos[4]) && COPIAR(p->telefono, campos[5]) &&
           COPIAR(p->correo, campos[6]) && COPIAR(p->escuela, campos[7]);
}

int leer_propietarios(Propietario lista[])
{
    return leer_archivo(&formato_propietarios, lista);
}

int guardar_propietario(const Propietario *p)
{
    return agregar_linea(&formato_propietarios, p);
}

int actualizar_propietario(const Propietario *p)
{
    Propietario lista[MAX_REGISTROS];
    int total = leer_propietarios(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (lista[i].id == p->id) {
            lista[i] = *p;
            return escribir_archivo(&formato_propietarios, lista, (size_t)total);
        }
    }
    return -1;   /* No existe ese id */
}

int eliminar_propietario(int id)
{
    Propietario lista[MAX_REGISTROS];
    int total = leer_propietarios(lista);
    if (total < 0) return -1;
    int quedan = 0;
    for (int i = 0; i < total; i++)
        if (lista[i].id != id) lista[quedan++] = lista[i];
    if (quedan == total) return -1;   /* No existe ese id */
    return escribir_archivo(&formato_propietarios, lista, (size_t)quedan);
}

/* ===================== 3. Vehículos ===================== */

static void escribir_vehiculo(FILE *f, const void *registro)
{
    const Vehiculo *v = registro;
    escribir_numero(f, v->id, 0);
    escribir_numero(f, v->tipo, 0);
    TEXTO(f, v->placa, 0);
    TEXTO(f, v->marca, 0);
    TEXTO(f, v->modelo, 0);
    escribir_numero(f, v->anio, 0);
    TEXTO(f, v->color, 0);
    escribir_numero(f, v->id_propietario, 1);
}

static int leer_vehiculo(char *campos[], int cantidad, void *registro)
{
    Vehiculo *v = registro;
    return cantidad == 8 &&
           convertir_entero(campos[0], &v->id) && convertir_entero(campos[1], &v->tipo) &&
           COPIAR(v->placa, campos[2]) && COPIAR(v->marca, campos[3]) &&
           COPIAR(v->modelo, campos[4]) && convertir_entero(campos[5], &v->anio) &&
           COPIAR(v->color, campos[6]) && convertir_entero(campos[7], &v->id_propietario);
}

int leer_vehiculos(Vehiculo lista[])
{
    return leer_archivo(&formato_vehiculos, lista);
}

int guardar_vehiculo(const Vehiculo *v)
{
    return agregar_linea(&formato_vehiculos, v);
}

int actualizar_vehiculo(const Vehiculo *v)
{
    Vehiculo lista[MAX_REGISTROS];
    int total = leer_vehiculos(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (lista[i].id == v->id) {
            lista[i] = *v;
            return escribir_archivo(&formato_vehiculos, lista, (size_t)total);
        }
    }
    return -1;
}

int eliminar_vehiculos_de_propietario(int id_propietario)
{
    Vehiculo lista[MAX_REGISTROS];
    int total = leer_vehiculos(lista), quedan = 0;
    if (total < 0) return -1;
    for (int i = 0; i < total; i++)
        if (lista[i].id_propietario != id_propietario) lista[quedan++] = lista[i];
    if (quedan == total) return 0;
    if (escribir_archivo(&formato_vehiculos, lista, (size_t)quedan) != 0) return -1;
    return total - quedan;
}

/* ===================== 4. Usuarios ===================== */

static void escribir_usuario(FILE *f, const void *registro)
{
    const Usuario *u = registro;
    TEXTO(f, u->nombre, 0);
    escribir_numero(f, u->rol, 0);
    escribir_numero(f, u->id_propietario, 0);
    escribir_numero(f, u->estado, 0);
    TEXTO(f, u->token, 0);
    TEXTO(f, u->clave_hash, 1);
}

static int leer_usuario(char *campos[], int cantidad, void *registro)
{
    Usuario *u = registro;
    return cantidad == 6 &&
           COPIAR(u->nombre, campos[0]) && convertir_entero(campos[1], &u->rol) &&
           convertir_entero(campos[2], &u->id_propietario) && convertir_entero(campos[3], &u->estado) &&
           COPIAR(u->token, campos[4]) && COPIAR(u->clave_hash, campos[5]) &&
           usuario_tiene_formato_valido(u);
}

/* Revisa que una cuenta leída del archivo tenga sentido. */
static int usuario_tiene_formato_valido(const Usuario *u)
{
    return memchr(u->nombre, '\0', sizeof(u->nombre)) != NULL &&
           u->nombre[0] != '\0' &&
           memchr(u->clave_hash, '\0', sizeof(u->clave_hash)) != NULL &&
           (strncmp(u->clave_hash, "$6$", 3) == 0 || strncmp(u->clave_hash, "LEGACY:", 7) == 0) &&
           (u->rol == ROL_USUARIO || u->rol == ROL_ADMIN) &&
           u->id_propietario >= 0 && u->id_propietario <= MAX_REGISTROS &&
           memchr(u->token, '\0', sizeof(u->token)) != NULL &&
           (u->estado == CUENTA_ACTIVA ||
            (u->estado == CUENTA_PENDIENTE && strlen(u->token) == LONGITUD_TOKEN));
}

int leer_usuarios(Usuario lista[])
{
    return leer_archivo(&formato_usuarios, lista);
}

int guardar_usuario(const Usuario *u)
{
    return agregar_linea(&formato_usuarios, u);
}

int reemplazar_usuario(const char *nombre_anterior, const Usuario *nuevo)
{
    Usuario lista[MAX_REGISTROS];
    int total = leer_usuarios(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (strcmp(lista[i].nombre, nombre_anterior) == 0) {
            lista[i] = *nuevo;
            return escribir_archivo(&formato_usuarios, lista, (size_t)total);
        }
    }
    return -1;
}

int eliminar_usuario(const char *nombre)
{
    Usuario lista[MAX_REGISTROS];
    int total = leer_usuarios(lista), quedan = 0;
    if (total < 0) return -1;
    for (int i = 0; i < total; i++)
        if (strcmp(lista[i].nombre, nombre) != 0) lista[quedan++] = lista[i];
    if (quedan == total) return -1;   /* No existe esa cuenta */
    return escribir_archivo(&formato_usuarios, lista, (size_t)quedan);
}

int guardar_todos_los_usuarios(const Usuario lista[], int total)
{
    if (total < 0 || total > MAX_REGISTROS) return -1;
    return escribir_archivo(&formato_usuarios, lista, (size_t)total);
}

/* ===================== 5. Movimientos ===================== */

static void escribir_movimiento(FILE *f, const void *registro)
{
    const Movimiento *m = registro;
    escribir_numero(f, m->id, 0);
    escribir_numero(f, m->id_vehiculo, 0);
    escribir_numero(f, m->tipo, 0);
    TEXTO(f, m->placa, 0);
    TEXTO(f, m->usuario, 0);
    TEXTO(f, m->fecha, 1);
}

static int leer_movimiento(char *campos[], int cantidad, void *registro)
{
    Movimiento *m = registro;
    return cantidad == 6 &&
           convertir_entero(campos[0], &m->id) && convertir_entero(campos[1], &m->id_vehiculo) &&
           convertir_entero(campos[2], &m->tipo) && COPIAR(m->placa, campos[3]) &&
           COPIAR(m->usuario, campos[4]) && COPIAR(m->fecha, campos[5]);
}

/* El archivo de movimientos crece sin límite (es el historial completo).
 * Estas funciones lo recorren entero sin guardarlo todo en memoria. */

/* --- Últimos movimientos (con filtro opcional de placa) --- */
typedef struct {
    Movimiento *lista;      /* Se usa como anillo: el más nuevo pisa al más viejo */
    const char *filtro;
    int coincidencias;
} UltimosMovimientos;

static int guardar_si_coincide(const void *registro, void *contexto)
{
    UltimosMovimientos *u = contexto;
    const Movimiento *m = registro;
    if (u->filtro[0] == '\0' || strcasestr(m->placa, u->filtro) != NULL) {
        u->lista[u->coincidencias % MAX_REGISTROS] = *m;
        u->coincidencias++;
    }
    return 1;
}

int leer_ultimos_movimientos(Movimiento lista[], const char *filtro, int *coincidencias)
{
    UltimosMovimientos u = { lista, filtro ? filtro : "", 0 };
    Movimiento registro;
    *coincidencias = 0;
    if (recorrer_archivo(&formato_movimientos, &registro, guardar_si_coincide, &u) < 0) return -1;
    *coincidencias = u.coincidencias;
    if (u.coincidencias <= MAX_REGISTROS) return u.coincidencias;

    /* El anillo dio vueltas: el más viejo está en "inicio"; se acomoda en orden */
    Movimiento ordenados[MAX_REGISTROS];   /* Local (no static): varios hilos leen a la vez */
    int inicio = u.coincidencias % MAX_REGISTROS;
    for (int i = 0; i < MAX_REGISTROS; i++) ordenados[i] = lista[(inicio + i) % MAX_REGISTROS];
    memcpy(lista, ordenados, sizeof(ordenados));
    return MAX_REGISTROS;
}

/* --- Último movimiento de un vehículo --- */
typedef struct {
    int id_vehiculo;
    int encontrado;
    int id_mayor;
    Movimiento *ultimo;
} BuscarUltimo;

static int recordar_si_es_del_vehiculo(const void *registro, void *contexto)
{
    BuscarUltimo *b = contexto;
    const Movimiento *m = registro;
    if (m->id > b->id_mayor) b->id_mayor = m->id;
    if (m->id_vehiculo == b->id_vehiculo) { *b->ultimo = *m; b->encontrado = 1; }
    return 1;
}

int ultimo_movimiento_de_vehiculo(int id_vehiculo, Movimiento *ultimo, int *id_mayor)
{
    BuscarUltimo b = { id_vehiculo, 0, 0, ultimo };
    Movimiento registro;
    if (recorrer_archivo(&formato_movimientos, &registro, recordar_si_es_del_vehiculo, &b) < 0) return -1;
    *id_mayor = b.id_mayor;
    return b.encontrado;
}

/* --- Vehículos que siguen dentro --- */
typedef struct {
    const Vehiculo *vehiculos;
    int num_vehiculos;
    Movimiento *ultimo;     /* ultimo[i]: último movimiento de vehiculos[i] (id 0 = ninguno) */
} UltimoDeCadaUno;

static int recordar_ultimo_de_cada_uno(const void *registro, void *contexto)
{
    UltimoDeCadaUno *u = contexto;
    const Movimiento *m = registro;
    for (int i = 0; i < u->num_vehiculos; i++)
        if (u->vehiculos[i].id == m->id_vehiculo) u->ultimo[i] = *m;
    return 1;
}

static int comparar_por_id(const void *a, const void *b)
{
    const Movimiento *x = a, *y = b;
    return (x->id > y->id) - (x->id < y->id);
}

int leer_vehiculos_dentro(const Vehiculo vehiculos[], int num_vehiculos, Movimiento dentro[])
{
    Movimiento ultimo[MAX_REGISTROS];   /* Local (no static): varios hilos leen a la vez */
    Movimiento registro;
    if (num_vehiculos > MAX_REGISTROS) num_vehiculos = MAX_REGISTROS;
    memset(ultimo, 0, sizeof(ultimo));
    UltimoDeCadaUno u = { vehiculos, num_vehiculos, ultimo };
    if (recorrer_archivo(&formato_movimientos, &registro, recordar_ultimo_de_cada_uno, &u) < 0) return -1;

    int total = 0;
    for (int i = 0; i < num_vehiculos; i++)
        if (ultimo[i].id != 0 && ultimo[i].tipo == MOVIMIENTO_ENTRADA) dentro[total++] = ultimo[i];
    qsort(dentro, (size_t)total, sizeof(Movimiento), comparar_por_id);   /* Por hora de entrada */
    return total;
}

int guardar_movimiento(const Movimiento *m)
{
    return agregar_linea(&formato_movimientos, m);
}

/* ===================== 6. Conversión de los .dat binarios ===================== */

/* Formatos binarios de usuarios.dat de versiones anteriores. */
typedef struct {                 /* v1: la contraseña era un número de 64 bits */
    char nombre[32];
    unsigned long long clave_hash;
    int rol;
    int id_propietario;
} UsuarioV1;

typedef struct {                 /* v2: contraseña con crypt, sin estado ni token */
    char nombre[TAM_USUARIO];
    char clave_hash[TAM_HASH];
    int rol;
    int id_propietario;
} UsuarioV2;

typedef union {                  /* Espacio para leer cualquier .dat */
    Propietario propietarios[MAX_REGISTROS];
    Vehiculo vehiculos[MAX_REGISTROS];
    Usuario usuarios[MAX_REGISTROS];
    UsuarioV2 usuarios_v2[MAX_REGISTROS];
    UsuarioV1 usuarios_v1[MAX_REGISTROS];
    Movimiento movimientos[MAX_REGISTROS];
} DatosBinarios;

static int leer_binario(const char *archivo, void *lista, size_t tam_registro);
static int leer_usuarios_binario(const char *archivo, Usuario lista[]);
static int convertir_un_archivo(const FormatoArchivo *formato, const char *archivo_dat);

/* Devuelve cuántos registros de tam_registro tiene el archivo (todos leídos en
 * lista), o -1 si su tamaño no corresponde a ese tipo de registro. */
static int leer_binario(const char *archivo, void *lista, size_t tam_registro)
{
    FILE *f = fopen(archivo, "rb");
    if (!f) return -1;
    long bytes = -1;
    if (fseek(f, 0, SEEK_END) == 0) bytes = ftell(f);
    rewind(f);
    size_t leidos = 0;
    int valido = bytes >= 0 && bytes % (long)tam_registro == 0 &&
                 bytes <= (long)(MAX_REGISTROS * tam_registro);
    if (valido) {
        leidos = fread(lista, tam_registro, MAX_REGISTROS, f);
        valido = !ferror(f);
    }
    if (fclose(f) != 0) valido = 0;
    return valido ? (int)leidos : -1;
}

/* Lee un usuarios.dat en el formato actual, v2 o v1. Como el tamaño del
 * archivo puede coincidir con más de un formato, se revisa que los datos
 * tengan sentido antes de aceptarlos. */
static int leer_usuarios_binario(const char *archivo, Usuario lista[])
{
    static DatosBinarios datos;   /* Grande: mejor fuera de la pila */
    int total = leer_binario(archivo, datos.usuarios, sizeof(Usuario));
    int valido = total >= 0;
    for (int i = 0; valido && i < total; i++) valido = usuario_tiene_formato_valido(&datos.usuarios[i]);
    if (valido) {
        memcpy(lista, datos.usuarios, (size_t)total * sizeof(Usuario));
        return total;
    }

    total = leer_binario(archivo, datos.usuarios_v2, sizeof(UsuarioV2));
    valido = total >= 0;
    for (int i = 0; valido && i < total; i++) {
        memset(&lista[i], 0, sizeof(Usuario));
        memcpy(lista[i].nombre, datos.usuarios_v2[i].nombre, sizeof(lista[i].nombre));
        memcpy(lista[i].clave_hash, datos.usuarios_v2[i].clave_hash, sizeof(lista[i].clave_hash));
        lista[i].rol = datos.usuarios_v2[i].rol;
        lista[i].id_propietario = datos.usuarios_v2[i].id_propietario;
        lista[i].estado = CUENTA_ACTIVA;
        valido = usuario_tiene_formato_valido(&lista[i]);
    }
    if (valido) return total;

    /* v1: la contraseña queda como "LEGACY:XXXX" y el servidor la vuelve a
     * proteger con crypt() la próxima vez que ese usuario inicie sesión. */
    total = leer_binario(archivo, datos.usuarios_v1, sizeof(UsuarioV1));
    valido = total >= 0;
    for (int i = 0; valido && i < total; i++) {
        const UsuarioV1 *viejo = &datos.usuarios_v1[i];
        valido = memchr(viejo->nombre, '\0', sizeof(viejo->nombre)) != NULL && viejo->nombre[0] != '\0' &&
                 (viejo->rol == ROL_USUARIO || viejo->rol == ROL_ADMIN);
        if (!valido) continue;
        memset(&lista[i], 0, sizeof(Usuario));
        memcpy(lista[i].nombre, viejo->nombre, sizeof(lista[i].nombre));
        snprintf(lista[i].clave_hash, sizeof(lista[i].clave_hash), "LEGACY:%016llX", viejo->clave_hash);
        lista[i].rol = viejo->rol;
        lista[i].id_propietario = viejo->id_propietario >= 0 && viejo->id_propietario <= MAX_REGISTROS
                                  ? viejo->id_propietario : 0;
    }
    return valido ? total : -1;
}

/* Convierte UN .dat a su .txt y borra el .dat.
 * 1 = convertido, 0 = no había nada que convertir, -1 = error. */
static int convertir_un_archivo(const FormatoArchivo *formato, const char *archivo_dat)
{
    static DatosBinarios datos;
    if (access(formato->archivo, F_OK) == 0) return 0;   /* Ya existe el .txt */
    if (access(archivo_dat, F_OK) != 0) return 0;        /* No hay .dat */

    int total = formato == &formato_usuarios
                ? leer_usuarios_binario(archivo_dat, datos.usuarios)
                : leer_binario(archivo_dat, &datos, formato->tam_registro);
    if (total < 0) return -1;
    if (escribir_archivo(formato, &datos, (size_t)total) != 0) return -1;

    if (remove(archivo_dat) != 0) return -1;
    return 1;
}

int convertir_archivos_dat(int *usuarios_convertidos)
{
    const FormatoArchivo *formatos[] = { &formato_propietarios, &formato_vehiculos,
                                         &formato_usuarios, &formato_movimientos };
    const char *viejos[] = { "propietarios.dat", "vehiculos.dat", "usuarios.dat", "movimientos.dat" };
    int convertidos = 0;
    *usuarios_convertidos = 0;
    for (int i = 0; i < 4; i++) {
        int resultado = convertir_un_archivo(formatos[i], viejos[i]);
        if (resultado < 0) {
            fprintf(stderr, "No se pudo convertir %s a %s.\n", viejos[i], formatos[i]->archivo);
            return -1;
        }
        convertidos += resultado;
        if (resultado == 1 && formatos[i] == &formato_usuarios) *usuarios_convertidos = 1;
    }
    return convertidos;
}
