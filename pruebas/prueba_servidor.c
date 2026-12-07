/*
 * prueba_servidor.c
 * -----------------
 * Prueba automática del SERVIDOR: se conecta como si fuera un cliente y
 * revisa que cada operación responda lo esperado (altas, errores, permisos,
 * entradas/salidas, cuentas).
 *
 * IMPORTANTE: necesita datos VACÍOS. Úsala en una carpeta aparte:
 *     make prueba
 *     mkdir /tmp/cv && cd /tmp/cv && /ruta/al/proyecto/servidor     (terminal 1)
 *     /ruta/al/proyecto/pruebas/prueba_servidor                     (terminal 2)
 * Al final imprime "FALLOS: 0" si todo está bien.
 */
#include <stdio.h>
#include <string.h>
#include <locale.h>
#include "../memoria.h"
static int fallos=0;
static int pedir(int op){ memoria->operacion=op; sem_post(sem_peticion); if(cliente_esperar_respuesta(10000)!=1){printf("SIN RESPUESTA\n");return -1;} return memoria->correcto;}
#define ESPERA(cond,desc) do{ int _r=(cond); printf("%s %-55s | %s\n", _r?"OK  ":"FALLA", desc, memoria->mensaje); if(!_r) fallos++; }while(0)
int main(void){
  setlocale(LC_ALL,"C.UTF-8");
  if(cliente_conectar()){printf("no conecta\n");return 1;}
  /* sin sesion */
  ESPERA(pedir(LISTA_PROPIETARIOS)==0,"sin sesion no lista");
  strcpy(memoria->usuario,"admin"); strcpy(memoria->contrasena,"AdminCV2026!");
  ESPERA(pedir(INICIAR_SESION)==0,"clave vieja del codigo ya no sirve");
  strcpy(memoria->usuario,"admin"); strcpy(memoria->contrasena,"Admin-Emilio123!");
  ESPERA(pedir(INICIAR_SESION)==1 && memoria->rol==ROL_ADMIN,"login admin con clave del README");
  Propietario p; memset(&p,0,sizeof p); p.tipo=0; strcpy(p.identificador,"2023630001"); strcpy(p.nombre,"José"); strcpy(p.apellidos,"Muñoz Pérez"); strcpy(p.telefono,"5512345678"); strcpy(p.correo,"jose@ipn.mx");
  memoria->propietario=p; ESPERA(pedir(ALTA_PROPIETARIO)==1,"alta propietario 1");
  memoria->propietario=p; ESPERA(pedir(ALTA_PROPIETARIO)==0,"identificador duplicado");
  strcpy(p.identificador,"EMP777"); strcpy(p.telefono,"123"); memoria->propietario=p; ESPERA(pedir(ALTA_PROPIETARIO)==0 && strstr(memoria->mensaje,"Teléfono"),"telefono invalido con mensaje especifico");
  p.telefono[0]=0; memset(p.nombre,'A',sizeof p.nombre); memoria->propietario=p; ESPERA(pedir(ALTA_PROPIETARIO)==1,"nombre sin terminar se recorta (no se desborda)");
  Vehiculo v; memset(&v,0,sizeof v); v.tipo=0; strcpy(v.placa,"abc-1234"); strcpy(v.marca,"Nissan"); v.id_propietario=1; v.anio=2020;
  memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==1,"alta vehiculo");
  v.id_propietario=99; strcpy(v.placa,"XYZ-9999"); memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==0,"propietario inexistente");
  v.id_propietario=2; v.tipo=5; v.placa[0]=0; memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==1 && strstr(memoria->mensaje,"IPN-0002"),"bicicleta sin placa genera IPN");
  v.tipo=0; v.placa[0]=0; memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==0,"auto sin placa rechazado");
  ESPERA(pedir(LISTA_VEHICULOS)==1 && memoria->total==2 && strcmp(memoria->propietarios[0].nombre,"José")==0,"lista vehiculos con dueño");
  memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_SALIDA; strcpy(memoria->movimiento.placa,"ABC-1234");
  ESPERA(pedir(REGISTRAR_MOVIMIENTO)==0,"salida sin entrada rechazada");
  memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; strcpy(memoria->movimiento.placa,"abc-1234"); ESPERA(pedir(REGISTRAR_MOVIMIENTO)==1,"entrada");
  memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; memoria->movimiento.id_vehiculo=1; ESPERA(pedir(REGISTRAR_MOVIMIENTO)==0,"doble entrada por ID rechazada");
  memoria->movimiento.tipo=MOVIMIENTO_SALIDA; ESPERA(pedir(REGISTRAR_MOVIMIENTO)==1,"salida");
  ESPERA(pedir(LISTA_MOVIMIENTOS)==1 && memoria->total==2 && strcmp(memoria->movimientos[0].usuario,"admin")==0,"historial");
  /* modificar propietario con id inexistente */
  p.id=50; strcpy(p.nombre,"Ana"); memoria->propietario=p; ESPERA(pedir(MODIFICAR_PROPIETARIO)==0,"modificar propietario inexistente");
  /* crear usuario anonimo */
  ESPERA(pedir(CERRAR_SESION)==1,"cerrar sesion admin");
  memset(&memoria->usuario_nuevo,0,sizeof(Usuario)); strcpy(memoria->usuario_nuevo.nombre,"jose.m"); memoria->usuario_nuevo.rol=ROL_USUARIO; strcpy(memoria->contrasena_nueva,"Auto2026!"); strcpy(memoria->propietario.identificador,"2023630001");
  ESPERA(pedir(CREAR_USUARIO)==1,"crear cuenta sin sesion");
  strcpy(memoria->usuario_nuevo.nombre,"JOSE.M"); strcpy(memoria->contrasena_nueva,"Auto2026!"); ESPERA(pedir(CREAR_USUARIO)==0,"nombre repetido ignorando mayusculas");
  strcpy(memoria->usuario,"jose.m"); strcpy(memoria->contrasena,"Auto2026!"); ESPERA(pedir(INICIAR_SESION)==1 && memoria->rol==ROL_USUARIO,"login usuario");
  ESPERA(pedir(LISTA_VEHICULOS)==1 && memoria->total==1,"usuario ve solo su vehiculo");
  ESPERA(pedir(LISTA_USUARIOS)==0,"usuario no puede listar cuentas");
  Propietario yo=memoria->propietario; memset(&yo,0,sizeof yo); strcpy(yo.nombre,"Josué"); strcpy(yo.apellidos,"Muñoz"); strcpy(yo.correo,"malo@"); memoria->propietario=yo;
  ESPERA(pedir(ACTUALIZAR_DATOS_PERFIL)==0 && strstr(memoria->mensaje,"Correo"),"perfil con correo malo");
  yo.correo[0]=0; memoria->propietario=yo; ESPERA(pedir(ACTUALIZAR_DATOS_PERFIL)==1,"perfil ok");
  pedir(CERRAR_SESION);
  cliente_desconectar();
  printf("\nFALLOS: %d\n",fallos); return fallos!=0;
}
