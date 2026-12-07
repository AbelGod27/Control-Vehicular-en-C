/*
 * archivos.c
 * ----------
 * Archivos binarios del sistema (ver reglas en archivos.h).
 *
 * Contenido:
 *   1. Funciones genéricas (sirven para cualquier tipo de registro)
 *   2. Propietarios
 *   3. Vehículos
 *   4. Usuarios (incluye la conversión del formato antiguo)
 *   5. Movimientos
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "archivos.h"

/* Formato antiguo de usuarios.dat (la contraseña era un número de 64 bits).
 * Se conserva solo para convertir archivos viejos al formato nuevo. */
typedef struct {
    char nombre[32];
    unsigned long long clave_hash;
    int rol;
    int id_propietario;
} UsuarioAnterior;

/* Formato de la versión 2 (contraseña con crypt, pero sin estado ni token).
 * Se conserva para convertir esos archivos: sus cuentas quedan ACTIVAS. */
typedef struct {
    char nombre[TAM_USUARIO];
    char clave_hash[TAM_HASH];
    int rol;
    int id_propietario;
} UsuarioV2;

/* ===================== Prototipos internos ===================== */

static int leer_registros(const char *archivo, void *lista, size_t tam_registro);
static int agregar_registro(const char *archivo, const void *registro, size_t tam_registro);
static int escribir_archivo_completo(const char *archivo, const void *datos,
                                     size_t tam_registro, size_t cantidad);
static long tamano_archivo(FILE *f);
static int usuario_tiene_formato_valido(const Usuario *u);
static int convertir_usuarios_anteriores(FILE *f, Usuario lista[]);
static int convertir_usuarios_v2(FILE *f, Usuario lista[]);

/* ===================== 1. Funciones genéricas ===================== */

/* Lee todos los registros de un archivo (máximo MAX_REGISTROS).
 * Devuelve cuántos leyó, 0 si el archivo no existe, -1 si está dañado. */
static int leer_registros(const char *archivo, void *lista, size_t tam_registro)
{
    FILE *f = fopen(archivo, "rb");
    if (!f) return errno == ENOENT ? 0 : -1;
    (void)fchmod(fileno(f), S_IRUSR | S_IWUSR);

    long bytes = tamano_archivo(f);
    /* El tamaño debe ser múltiplo exacto del registro y no pasar del máximo */
    if (bytes < 0 || bytes % (long)tam_registro != 0 ||
        bytes > (long)(MAX_REGISTROS * tam_registro)) {
        fclose(f);
        return -1;
    }
    size_t leidos = fread(lista, tam_registro, MAX_REGISTROS, f);
    int error = ferror(f);
    int cerrado = fclose(f) == 0;
    return (error || !cerrado) ? -1 : (int)leidos;
}

/* Agrega un registro al final del archivo (lo crea si no existe). */
static int agregar_registro(const char *archivo, const void *registro, size_t tam_registro)
{
    FILE *f = fopen(archivo, "ab");
    if (!f) return -1;
    (void)fchmod(fileno(f), S_IRUSR | S_IWUSR);
    int escrito = fwrite(registro, tam_registro, 1, f) == 1;
    int cerrado = fclose(f) == 0;
    return (escrito && cerrado) ? 0 : -1;
}

/* Reescribe el archivo completo de forma segura: primero escribe un archivo
 * temporal y luego lo renombra. Así, si algo falla, el original no se pierde. */
static int escribir_archivo_completo(const char *archivo, const void *datos,
                                     size_t tam_registro, size_t cantidad)
{
    char temporal[128];
    if (snprintf(temporal, sizeof(temporal), "%s.tmp", archivo) >= (int)sizeof(temporal)) return -1;
    FILE *f = fopen(temporal, "wb");
    if (!f) return -1;
    int escrito = cantidad == 0 || fwrite(datos, tam_registro, cantidad, f) == cantidad;
    int cerrado = fclose(f) == 0;
    if (!escrito || !cerrado || rename(temporal, archivo) != 0) {
        remove(temporal);
        return -1;
    }
    (void)chmod(archivo, S_IRUSR | S_IWUSR);
    return 0;
}

/* Devuelve el tamaño del archivo en bytes y regresa al inicio. -1 si falla. */
static long tamano_archivo(FILE *f)
{
    if (fseek(f, 0, SEEK_END) != 0) return -1;
    long bytes = ftell(f);
    rewind(f);
    return bytes;
}

/* ===================== 2. Propietarios ===================== */

int leer_propietarios(Propietario lista[])
{
    return leer_registros(ARCHIVO_PROPIETARIOS, lista, sizeof(Propietario));
}

int guardar_propietario(const Propietario *p)
{
    return agregar_registro(ARCHIVO_PROPIETARIOS, p, sizeof(*p));
}

int actualizar_propietario(const Propietario *p)
{
    Propietario lista[MAX_REGISTROS];
    int total = leer_propietarios(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (lista[i].id == p->id) {
            lista[i] = *p;
            return escribir_archivo_completo(ARCHIVO_PROPIETARIOS, lista,
                                             sizeof(Propietario), (size_t)total);
        }
    }
    return -1;   /* No existe ese id */
}

/* ===================== 3. Vehículos ===================== */

int leer_vehiculos(Vehiculo lista[])
{
    return leer_registros(ARCHIVO_VEHICULOS, lista, sizeof(Vehiculo));
}

int guardar_vehiculo(const Vehiculo *v)
{
    return agregar_registro(ARCHIVO_VEHICULOS, v, sizeof(*v));
}

int actualizar_vehiculo(const Vehiculo *v)
{
    Vehiculo lista[MAX_REGISTROS];
    int total = leer_vehiculos(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (lista[i].id == v->id) {
            lista[i] = *v;
            return escribir_archivo_completo(ARCHIVO_VEHICULOS, lista,
                                             sizeof(Vehiculo), (size_t)total);
        }
    }
    return -1;
}

/* ===================== 4. Usuarios ===================== */

/* Lee usuarios.dat. Si está en un formato anterior (v1 o v2), lo convierte
 * y lo reescribe en el formato nuevo. Como el tamaño del archivo puede
 * coincidir con más de un formato, cada intento revisa que los datos
 * tengan sentido antes de aceptarlos. */
int leer_usuarios(Usuario lista[])
{
    FILE *f = fopen(ARCHIVO_USUARIOS, "rb");
    if (!f) return errno == ENOENT ? 0 : -1;
    (void)fchmod(fileno(f), S_IRUSR | S_IWUSR);

    long bytes = tamano_archivo(f);
    if (bytes <= 0) {
        fclose(f);
        return bytes == 0 ? 0 : -1;
    }

    /* Intento 1: formato actual */
    if (bytes % (long)sizeof(Usuario) == 0 && bytes <= (long)(MAX_REGISTROS * sizeof(Usuario))) {
        Usuario leidos[MAX_REGISTROS];
        size_t total = fread(leidos, sizeof(Usuario), MAX_REGISTROS, f);
        int valido = !ferror(f);
        for (size_t i = 0; valido && i < total; i++)
            valido = usuario_tiene_formato_valido(&leidos[i]);
        if (valido) {
            fclose(f);
            memcpy(lista, leidos, total * sizeof(Usuario));
            return (int)total;
        }
        rewind(f);
    }

    /* Intento 2: formato v2 (sin estado ni token) */
    if (bytes % (long)sizeof(UsuarioV2) == 0 && bytes <= (long)(MAX_REGISTROS * sizeof(UsuarioV2))) {
        int total = convertir_usuarios_v2(f, lista);
        if (total >= 0) {
            fclose(f);
            if (escribir_archivo_completo(ARCHIVO_USUARIOS, lista, sizeof(Usuario), (size_t)total) != 0) return -1;
            return total;
        }
        rewind(f);
    }

    /* Intento 3: formato antiguo (v1) */
    if (bytes % (long)sizeof(UsuarioAnterior) == 0 &&
        bytes <= (long)(MAX_REGISTROS * sizeof(UsuarioAnterior)))
        return convertir_usuarios_anteriores(f, lista);   /* Cierra f */

    fclose(f);
    return -1;
}

int guardar_usuario(const Usuario *u)
{
    return agregar_registro(ARCHIVO_USUARIOS, u, sizeof(*u));
}

int reemplazar_usuario(const char *nombre_anterior, const Usuario *nuevo)
{
    Usuario lista[MAX_REGISTROS];
    int total = leer_usuarios(lista);
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (strcmp(lista[i].nombre, nombre_anterior) == 0) {
            lista[i] = *nuevo;
            return escribir_archivo_completo(ARCHIVO_USUARIOS, lista, sizeof(Usuario), (size_t)total);
        }
    }
    return -1;
}

int eliminar_usuario(const char *nombre)
{
    Usuario lista[MAX_REGISTROS], restantes[MAX_REGISTROS];
    int total = leer_usuarios(lista), quedan = 0, encontrado = 0;
    if (total < 0) return -1;
    for (int i = 0; i < total; i++) {
        if (strcmp(lista[i].nombre, nombre) == 0) encontrado = 1;
        else restantes[quedan++] = lista[i];
    }
    if (!encontrado) return -1;
    return escribir_archivo_completo(ARCHIVO_USUARIOS, restantes, sizeof(Usuario), (size_t)quedan);
}

/* Revisa que un registro de usuario leído del archivo tenga sentido. */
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

/* Lee usuarios en formato v2 y los pasa al formato actual como cuentas
 * ACTIVAS. Devuelve cuántos leyó, o -1 si los datos no tienen sentido
 * (en ese caso f queda abierto para probar otro formato). */
static int convertir_usuarios_v2(FILE *f, Usuario lista[])
{
    UsuarioV2 v2[MAX_REGISTROS];
    size_t total = fread(v2, sizeof(UsuarioV2), MAX_REGISTROS, f);
    if (ferror(f)) return -1;
    for (size_t i = 0; i < total; i++) {
        memset(&lista[i], 0, sizeof(Usuario));
        memcpy(lista[i].nombre, v2[i].nombre, sizeof(lista[i].nombre));
        memcpy(lista[i].clave_hash, v2[i].clave_hash, sizeof(lista[i].clave_hash));
        lista[i].rol = v2[i].rol;
        lista[i].id_propietario = v2[i].id_propietario;
        lista[i].estado = CUENTA_ACTIVA;
        if (!usuario_tiene_formato_valido(&lista[i])) return -1;
    }
    return (int)total;
}

/* Convierte usuarios del formato antiguo. La contraseña antigua queda como
 * "LEGACY:XXXX"; el servidor la vuelve a proteger con crypt() la próxima vez
 * que ese usuario inicie sesión. Siempre cierra f. */
static int convertir_usuarios_anteriores(FILE *f, Usuario lista[])
{
    UsuarioAnterior anteriores[MAX_REGISTROS];
    size_t total = fread(anteriores, sizeof(UsuarioAnterior), MAX_REGISTROS, f);
    int error = ferror(f);
    int cerrado = fclose(f) == 0;
    if (error || !cerrado) return -1;

    for (size_t i = 0; i < total; i++) {
        const UsuarioAnterior *viejo = &anteriores[i];
        if (memchr(viejo->nombre, '\0', sizeof(viejo->nombre)) == NULL || viejo->nombre[0] == '\0' ||
            (viejo->rol != ROL_USUARIO && viejo->rol != ROL_ADMIN))
            return -1;
        memset(&lista[i], 0, sizeof(Usuario));
        memcpy(lista[i].nombre, viejo->nombre, sizeof(lista[i].nombre));   /* Ya se revisó que trae '\0' */
        snprintf(lista[i].clave_hash, sizeof(lista[i].clave_hash), "LEGACY:%016llX", viejo->clave_hash);
        lista[i].rol = viejo->rol;
        lista[i].id_propietario = viejo->id_propietario;
        if (lista[i].id_propietario < 0 || lista[i].id_propietario > MAX_REGISTROS)
            lista[i].id_propietario = 0;
    }
    if (escribir_archivo_completo(ARCHIVO_USUARIOS, lista, sizeof(Usuario), total) != 0) return -1;
    return (int)total;
}

/* ===================== 5. Movimientos ===================== */

int leer_movimientos(Movimiento lista[])
{
    return leer_registros(ARCHIVO_MOVIMIENTOS, lista, sizeof(Movimiento));
}

int guardar_movimiento(const Movimiento *m)
{
    return agregar_registro(ARCHIVO_MOVIMIENTOS, m, sizeof(*m));
}
