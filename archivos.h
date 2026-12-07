/*
 * archivos.h
 * ----------
 * Lectura y escritura de los archivos de texto (.txt) donde se guardan los
 * datos: una línea por registro, campos separados por '|' (ver archivos.c).
 * Solo el SERVIDOR usa estas funciones.
 *
 * Reglas generales:
 *   - leer_*      devuelven cuántos registros leyeron, o -1 si hubo error.
 *                 Si el archivo todavía no existe devuelven 0 (lista vacía).
 *   - guardar_*   agregan UN registro al final.     0 = bien, -1 = error.
 *   - actualizar_* reemplazan el registro con el mismo id. 0 = bien, -1 = error.
 */
#ifndef ARCHIVOS_H
#define ARCHIVOS_H

#include "comun.h"
#include "memoria.h"   /* Por la estructura Movimiento */

#define ARCHIVO_PROPIETARIOS "propietarios.txt"
#define ARCHIVO_VEHICULOS    "vehiculos.txt"
#define ARCHIVO_USUARIOS     "usuarios.txt"
#define ARCHIVO_MOVIMIENTOS  "movimientos.txt"

/* Propietarios */
int leer_propietarios(Propietario lista[]);
int guardar_propietario(const Propietario *p);
int actualizar_propietario(const Propietario *p);
int eliminar_propietario(int id);

/* Vehículos */
int leer_vehiculos(Vehiculo lista[]);
int guardar_vehiculo(const Vehiculo *v);
int actualizar_vehiculo(const Vehiculo *v);
int eliminar_vehiculos_de_propietario(int id_propietario);   /* Devuelve cuántos borró, -1 = error */

/* Usuarios (cuentas) */
int leer_usuarios(Usuario lista[]);
int guardar_usuario(const Usuario *u);
int reemplazar_usuario(const char *nombre_anterior, const Usuario *nuevo);
int eliminar_usuario(const char *nombre);
int guardar_todos_los_usuarios(const Usuario lista[], int total);   /* Reescribe el archivo completo */

/* Movimientos (entradas y salidas) */
/* El historial no tiene límite; a la memoria compartida solo van MAX_REGISTROS. */
/* Los últimos MAX_REGISTROS movimientos cuya placa contiene "filtro" (vacío =
 * todos), del más viejo al más nuevo. En *coincidencias queda cuántos hay en
 * todo el archivo. Devuelve cuántos dejó en lista, o -1 si hubo error. */
int leer_ultimos_movimientos(Movimiento lista[], const char *filtro, int *coincidencias);
/* Busca en todo el archivo el último movimiento del vehículo. En *id_mayor
 * deja el id más alto (el siguiente movimiento usa id_mayor + 1).
 * Devuelve 1 si lo encontró, 0 si nunca se ha movido, -1 si hubo error. */
int ultimo_movimiento_de_vehiculo(int id_vehiculo, Movimiento *ultimo, int *id_mayor);
/* De los vehículos dados, los que siguen dentro (su último movimiento es una
 * entrada): deja esa entrada en "dentro", ordenadas por hora. Devuelve cuántos. */
int leer_vehiculos_dentro(const Vehiculo vehiculos[], int num_vehiculos, Movimiento dentro[]);
int guardar_movimiento(const Movimiento *m);

/* Versiones anteriores guardaban los datos en .dat binarios. Si existe un .dat
 * y todavía no su .txt, lo convierte y borra el .dat.
 * Devuelve cuántos archivos convirtió, o -1 si alguno falló (ese .dat queda
 * intacto). usuarios_convertidos queda en 1 si se convirtió usuarios.dat. */
int convertir_archivos_dat(int *usuarios_convertidos);

#endif
