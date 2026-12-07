/*
 * archivos.h
 * ----------
 * Lectura y escritura de los archivos binarios donde se guardan los datos.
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

#define ARCHIVO_PROPIETARIOS "propietarios.dat"
#define ARCHIVO_VEHICULOS    "vehiculos.dat"
#define ARCHIVO_USUARIOS     "usuarios.dat"
#define ARCHIVO_MOVIMIENTOS  "movimientos.dat"

/* Propietarios */
int leer_propietarios(Propietario lista[]);
int guardar_propietario(const Propietario *p);
int actualizar_propietario(const Propietario *p);

/* Vehículos */
int leer_vehiculos(Vehiculo lista[]);
int guardar_vehiculo(const Vehiculo *v);
int actualizar_vehiculo(const Vehiculo *v);

/* Usuarios (cuentas) */
int leer_usuarios(Usuario lista[]);
int guardar_usuario(const Usuario *u);
int reemplazar_usuario(const char *nombre_anterior, const Usuario *nuevo);
int eliminar_usuario(const char *nombre);

/* Movimientos (entradas y salidas) */
int leer_movimientos(Movimiento lista[]);
int guardar_movimiento(const Movimiento *m);

#endif
