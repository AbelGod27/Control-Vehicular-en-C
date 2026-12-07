/*
 * prueba_servidor.c
 * -----------------
 * Prueba automática del SERVIDOR: se conecta como si fuera un cliente y
 * revisa que cada operación responda lo esperado (registro de cuentas,
 * validación con token, errores, permisos, vehículos, entradas/salidas).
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
#include <unistd.h>
#include <sys/wait.h>
#include "../memoria.h"
static int fallos=0;
static int pedir(int op){ memoria->operacion=op; sem_post(sem_peticion); if(cliente_esperar_respuesta(10000)!=1){printf("SIN RESPUESTA\n");return -1;} return memoria->correcto;}
#define ESPERA(cond,desc) do{ int _r=(cond); printf("%s %-55s | %s\n", _r?"OK  ":"FALLA", desc, memoria->mensaje); if(!_r) fallos++; }while(0)
/* Paso 1 de "Crear cuenta": tipo y boleta */
#define PASO1(t,boleta) do{ memset(&memoria->propietario,0,sizeof(Propietario)); memoria->propietario.tipo=(t); strcpy(memoria->propietario.identificador,boleta); }while(0)
/* Pasos 2 y 3: datos de la persona y contraseña (se envía con CREAR_USUARIO) */
#define SOLICITUD(t,boleta,nom) do{ PASO1(t,boleta); strcpy(memoria->propietario.nombre,nom); strcpy(memoria->propietario.apellidos,"López"); memset(&memoria->usuario_nuevo,0,sizeof(Usuario)); memoria->usuario_nuevo.rol=ROL_USUARIO; strcpy(memoria->contrasena_nueva,"Auto2026!"); memset(memoria->token,0,sizeof(memoria->token)); }while(0)
#define ENTRAR(u,c) do{ strcpy(memoria->usuario,u); strcpy(memoria->contrasena,c); }while(0)
#define VALIDAR(tok,si) do{ strcpy(memoria->token,tok); memoria->aprobar=(si); }while(0)
int main(void){
  setlocale(LC_ALL,"C.UTF-8");
  if(cliente_conectar()){printf("no conecta\n");return 1;}
  char t_jose[TAM_TOKEN], t_ana[TAM_TOKEN], t_visita[TAM_TOKEN], t_pedro[TAM_TOKEN], t_rosa[TAM_TOKEN];

  /* --- sin sesion: formato de boleta (paso 1) --- */
  ESPERA(pedir(LISTA_PROPIETARIOS)==0,"sin sesion no lista");
  PASO1(0,"1923630777"); ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"Boleta"),"boleta que no empieza con 20 rechazada");
  PASO1(0,"202363077");  ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"Boleta"),"boleta de 9 digitos rechazada");
  PASO1(4,"20236307AB"); ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"Boleta"),"egresado con letras rechazado");
  PASO1(0,"2099630778"); ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"Boleta"),"boleta con año futuro rechazada");
  PASO1(5,"INE123ABC");  ESPERA(pedir(VALIDAR_PROPIETARIO)==1,"visitante con INE alfanumerico aceptado");
  PASO1(0,"2023630001"); ESPERA(pedir(VALIDAR_PROPIETARIO)==1,"boleta libre");

  /* --- sin sesion: cada persona registra sus datos (pasos 2 y 3) --- */
  SOLICITUD(0,"2024630777","Ana"); strcpy(memoria->propietario.telefono,"123");
  ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"Teléfono"),"telefono invalido con mensaje especifico");
  SOLICITUD(0,"2024630777","Ana"); strcpy(memoria->propietario.correo,"malo@");
  ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"Correo"),"correo invalido rechazado");
  SOLICITUD(0,"2024630777","Ana"); strcpy(memoria->contrasena_nueva,"corta");
  ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"Contraseña") && strstr(memoria->mensaje,"mayúscula") && strstr(memoria->mensaje,"símbolo"),"contraseña debil: dice que le falta");
  SOLICITUD(0,"2024630777","J0sé"); strcpy(memoria->propietario.telefono,"55-12"); strcpy(memoria->propietario.correo,"jose.ipn.mx");
  ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"Corrige estos 3 datos") && strstr(memoria->mensaje,"Nombre: tiene \"0\"") && strstr(memoria->mensaje,"Teléfono: tiene \"-\"") && strstr(memoria->mensaje,"le falta la @"),"varios errores: los lista todos con su motivo");
  SOLICITUD(0,"2023630001","José"); strcpy(memoria->propietario.apellidos,"Muñoz Pérez"); strcpy(memoria->propietario.telefono,"5512345678"); strcpy(memoria->propietario.correo,"jose@ipn.mx"); strcpy(memoria->usuario_nuevo.nombre,"ignorado");
  ESPERA(pedir(CREAR_USUARIO)==1 && strlen(memoria->token)==LONGITUD_TOKEN && strcmp(memoria->usuario_nuevo.nombre,"2023630001")==0,"José: datos + cuenta pendiente con token");
  strcpy(t_jose,memoria->token);
  PASO1(0,"2023630001"); ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"ya tiene una cuenta"),"paso 1: boleta que ya tiene cuenta");
  SOLICITUD(0,"2023630001","Otro"); ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"ya tiene una cuenta"),"no se puede registrar la boleta de otro");
  SOLICITUD(0,"2024630777","Ana"); memset(memoria->propietario.nombre,'A',sizeof memoria->propietario.nombre);
  ESPERA(pedir(CREAR_USUARIO)==1,"nombre sin terminar se recorta (no se desborda)");
  strcpy(t_ana,memoria->token);
  SOLICITUD(5,"ine123abc","Mario");
  ESPERA(pedir(CREAR_USUARIO)==1 && strcmp(memoria->usuario_nuevo.nombre,"INE123ABC")==0,"visitante (INE en minusculas) queda en mayusculas");
  strcpy(t_visita,memoria->token);
  SOLICITUD(5,"ine999xyz","Pedro"); ESPERA(pedir(CREAR_USUARIO)==1 && strcmp(memoria->token,t_jose)!=0,"cada solicitud tiene su propio token");
  strcpy(t_pedro,memoria->token);
  SOLICITUD(0,"2022630500","Rosa"); ESPERA(pedir(CREAR_USUARIO)==1,"solicitud de Rosa");
  strcpy(t_rosa,memoria->token);
  /* Propietarios: 1 = José 2023630001, 2 = Ana 2024630777, 3 = INE123ABC, 4 = INE999XYZ (se rechazara con datos),
   * 5 = Rosa 2022630500 (se rechazara solo la cuenta y luego reclamara su registro) */
  ENTRAR("2023630001","Malo2026!"); ESPERA(pedir(INICIAR_SESION)==0 && memoria->token[0]==0,"pendiente con clave mala no revela token");
  ENTRAR("2023630001","Auto2026!"); ESPERA(pedir(INICIAR_SESION)==0 && strcmp(memoria->token,t_jose)==0,"pendiente no entra pero ve su token");
  VALIDAR(t_jose,1); ESPERA(pedir(CONSULTAR_TOKEN)==0 && pedir(VALIDAR_CUENTA)==0,"sin sesion no consulta ni valida tokens");

  /* --- admin: valida las solicitudes --- */
  ENTRAR("admin","Admin-Emilio123!"); ESPERA(pedir(INICIAR_SESION)==0,"clave anterior ya no sirve");
  { char con_cuenta[TAM_MENSAJE], sin_cuenta[TAM_MENSAJE];
    ENTRAR("admin","Equivocada1!"); pedir(INICIAR_SESION); snprintf(con_cuenta,sizeof(con_cuenta),"%s",memoria->mensaje);
    ENTRAR("nadie9999","Equivocada1!"); pedir(INICIAR_SESION); snprintf(sin_cuenta,sizeof(sin_cuenta),"%s",memoria->mensaje);
    ESPERA(strcmp(con_cuenta,sin_cuenta)==0 && strstr(con_cuenta,"Bloq May")!=NULL,"login fallido: mismo mensaje con pistas, exista o no la cuenta"); }
  ESPERA(error_en_inicio_sesion("","")!=NULL && strstr(error_en_inicio_sesion("",""),"2 datos")!=NULL,"login vacío señala los 2 campos");
  ESPERA(error_en_inicio_sesion("ab c","x")!=NULL && strstr(error_en_inicio_sesion("ab c","x"),"un espacio")!=NULL,"login con espacio lo señala");
  ESPERA(error_en_inicio_sesion("admin","admin")==NULL && error_en_inicio_sesion("2023630145","Prueba2026!")==NULL,"login con formato correcto no da error");
  ENTRAR("admin","admin"); ESPERA(pedir(INICIAR_SESION)==1 && memoria->rol==ROL_ADMIN,"login admin con clave del README");
  SOLICITUD(0,"2025630010","Laura"); ESPERA(pedir(CREAR_USUARIO)==0 && strstr(memoria->mensaje,"Crear cuenta"),"el admin ya no registra cuentas");
  ESPERA(pedir(LISTA_USUARIOS)==1 && memoria->total==6 && memoria->usuarios[1].estado==CUENTA_PENDIENTE && memoria->usuarios[1].token[0]==0,"lista muestra pendientes sin token");
  ESPERA(pedir(LISTA_PROPIETARIOS)==1 && memoria->total==5,"los datos de las solicitudes ya estan guardados");
  Vehiculo v; memset(&v,0,sizeof v); v.tipo=0; strcpy(v.placa,"abc-1234"); strcpy(v.marca,"Nissan"); v.id_propietario=1; v.anio=2020;
  memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==0 && strstr(memoria->mensaje,"validado"),"no hay vehiculos para propietario sin validar");
  VALIDAR("ABCDEFGH",1); ESPERA(pedir(CONSULTAR_TOKEN)==0,"token inexistente");
  char escrito[TAM_TOKEN]; strcpy(escrito,t_jose); for(char*c=escrito;*c;c++) if(*c>='A'&&*c<='Z') *c=(char)(*c-'A'+'a');
  VALIDAR(escrito,1); ESPERA(pedir(CONSULTAR_TOKEN)==1 && strcmp(memoria->usuario_nuevo.nombre,"2023630001")==0 && strcmp(memoria->propietario.nombre,"José")==0 && strcmp(memoria->propietario.telefono,"5512345678")==0 && memoria->usuario_nuevo.clave_hash[0]==0,"consultar token (en minusculas) muestra los datos escritos");
  VALIDAR(t_jose,1); ESPERA(pedir(VALIDAR_CUENTA)==1,"validar datos y activar cuenta de José");
  VALIDAR(t_jose,1); ESPERA(pedir(VALIDAR_CUENTA)==0,"token ya usado no sirve");
  VALIDAR(t_ana,1); ESPERA(pedir(VALIDAR_CUENTA)==1,"activar cuenta de Ana");
  VALIDAR(t_visita,1); ESPERA(pedir(VALIDAR_CUENTA)==1,"activar cuenta del visitante");
  VALIDAR(t_pedro,7); ESPERA(pedir(VALIDAR_CUENTA)==0,"decision no valida rechazada");
  VALIDAR(t_pedro,RECHAZAR_CON_DATOS); ESPERA(pedir(VALIDAR_CUENTA)==1 && strstr(memoria->mensaje,"sus datos"),"rechazar con datos borra cuenta y datos");
  VALIDAR(t_rosa,RECHAZAR_SOLO_CUENTA); ESPERA(pedir(VALIDAR_CUENTA)==1 && strstr(memoria->mensaje,"se conservan"),"rechazar solo la cuenta conserva los datos");
  ESPERA(pedir(LISTA_USUARIOS)==1 && memoria->total==4,"quedan 4 cuentas");
  ESPERA(pedir(LISTA_PROPIETARIOS)==1 && memoria->total==4,"quedan 4 propietarios");

  /* --- admin: vehiculos y control de acceso --- */
  memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==1,"alta vehiculo");
  v.id_propietario=99; strcpy(v.placa,"XYZ-9999"); memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==0,"propietario inexistente");
  v.id_propietario=3; v.tipo=5; v.placa[0]=0; memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==1 && strstr(memoria->mensaje,"IPN-0002"),"bicicleta sin placa genera IPN");
  v.tipo=0; v.placa[0]=0; memoria->vehiculo=v; ESPERA(pedir(ALTA_VEHICULO)==0,"auto sin placa rechazado");
  ESPERA(pedir(LISTA_VEHICULOS)==1 && memoria->total==2 && strcmp(memoria->propietarios[0].nombre,"José")==0,"lista vehiculos con dueño");
  memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_SALIDA; strcpy(memoria->movimiento.placa,"ABC-1234");
  ESPERA(pedir(REGISTRAR_MOVIMIENTO)==0 && strstr(memoria->mensaje,"nunca ha registrado una entrada"),"salida sin entrada rechazada (dice por que)");
  memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; strcpy(memoria->movimiento.placa,"abc-1234"); ESPERA(pedir(REGISTRAR_MOVIMIENTO)==1,"entrada");
  memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; memoria->movimiento.id_vehiculo=1; ESPERA(pedir(REGISTRAR_MOVIMIENTO)==0 && strstr(memoria->mensaje,"ya está dentro: entró el"),"doble entrada rechazada (dice desde cuando)");
  memoria->movimiento.tipo=MOVIMIENTO_SALIDA; ESPERA(pedir(REGISTRAR_MOVIMIENTO)==1,"salida");
  ESPERA(pedir(LISTA_MOVIMIENTOS)==1 && memoria->total==2 && strcmp(memoria->movimientos[0].usuario,"admin")==0,"historial");
  ESPERA(memoria->vehiculos[0].id==1 && memoria->vehiculos[2].id==0 && strcmp(memoria->propietarios[0].nombre,"José")==0 && memoria->propietarios[3].id==5 && memoria->propietarios[4].id==0,"historial trae vehiculos y dueños (terminan en id 0)");
  ESPERA(pedir(LISTA_USUARIOS)==1 && memoria->propietarios[0].id==1 && memoria->propietarios[4].id==0,"lista de cuentas trae los propietarios");

  /* --- historial sin límite: más de MAX_REGISTROS (200) movimientos --- */
  { int bien;
    /* IPN-0002 entra y se queda dentro mientras ABC-1234 entra y sale 250 veces */
    memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; memoria->movimiento.id_vehiculo=2;
    bien = pedir(REGISTRAR_MOVIMIENTO)==1;
    for (int i=0; i<250 && bien; i++) {
      memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.id_vehiculo=1;
      memoria->movimiento.tipo = i%2==0 ? MOVIMIENTO_ENTRADA : MOVIMIENTO_SALIDA;
      bien = pedir(REGISTRAR_MOVIMIENTO)==1;
    }
    ESPERA(bien,"251 movimientos más: el historial pasa de 200 (253)"); }
  memset(&memoria->movimiento,0,sizeof(Movimiento));
  ESPERA(pedir(LISTA_MOVIMIENTOS)==1 && memoria->total==200 && memoria->movimientos[0].id==54 && memoria->movimientos[199].id==253 && strstr(memoria->mensaje,"200 más recientes de 253"),"historial manda los 200 más recientes y avisa");
  strcpy(memoria->movimiento.placa,"ipn");
  ESPERA(pedir(LISTA_MOVIMIENTOS)==1 && memoria->total==1 && memoria->movimientos[0].id==3 && memoria->mensaje[0]==0,"filtro de placa busca en todo el historial");
  ESPERA(pedir(LISTA_DENTRO)==1 && memoria->total==1 && strcmp(memoria->movimientos[0].placa,"IPN-0002")==0,"dentro ahora: ve la entrada de hace 250 movimientos");
  memset(&memoria->movimiento,0,sizeof(Movimiento)); memoria->movimiento.tipo=MOVIMIENTO_ENTRADA; memoria->movimiento.id_vehiculo=2;
  ESPERA(pedir(REGISTRAR_MOVIMIENTO)==0 && strstr(memoria->mensaje,"ya está dentro"),"doble entrada se detecta aunque sea antigua");
  memoria->movimiento.tipo=MOVIMIENTO_SALIDA; ESPERA(pedir(REGISTRAR_MOVIMIENTO)==1,"su salida se registra (id 254)");
  ESPERA(pedir(LISTA_DENTRO)==1 && memoria->total==0,"ya no queda nadie dentro");

  /* --- quien ya esta registrado sin cuenta reclama su registro --- */
  pedir(CERRAR_SESION);
  PASO1(0,"2022630500"); ESPERA(pedir(VALIDAR_PROPIETARIO)==1 && memoria->total==1,"paso 1: registrada sin cuenta -> solo falta contraseña");
  PASO1(0,"2023630001"); ESPERA(pedir(VALIDAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"ya tiene una cuenta"),"paso 1: boleta con cuenta rechazada");
  SOLICITUD(0,"2022630500","Impostora"); ESPERA(pedir(CREAR_USUARIO)==1 && strcmp(memoria->usuario_nuevo.nombre,"2022630500")==0,"reclamar registro crea cuenta pendiente");
  strcpy(t_rosa,memoria->token);
  ENTRAR("admin","admin"); pedir(INICIAR_SESION);
  VALIDAR(t_rosa,APROBAR_CUENTA); ESPERA(pedir(CONSULTAR_TOKEN)==1 && strcmp(memoria->propietario.nombre,"Rosa")==0,"se conservan los datos guardados, no los escritos");
  VALIDAR(t_rosa,APROBAR_CUENTA); ESPERA(pedir(VALIDAR_CUENTA)==1,"activar cuenta de Rosa");

  /* --- si el admin elimina una cuenta en uso, esa sesion se cierra --- */
  { int al_padre[2], al_hijo[2]; char c=0;
    if(pipe(al_padre)||pipe(al_hijo)){printf("pipe fallo\n");return 1;}
    pid_t hijo=fork();
    if(hijo==0){   /* Otro cliente: Rosa inicia sesion y espera */
      if(cliente_conectar()) _exit(2);
      ENTRAR("2022630500","Auto2026!"); c=(char)(pedir(INICIAR_SESION)==1);
      if(write(al_padre[1],&c,1)!=1) _exit(3);
      if(read(al_hijo[0],&c,1)!=1) _exit(3);
      int cerrada=memoria->sesion_cerrada==1;
      int negada=pedir(LISTA_PROPIETARIOS)==0;
      cliente_desconectar(); _exit(cerrada && negada ? 0 : 1);
    }
    ESPERA(read(al_padre[0],&c,1)==1 && c==1,"Rosa inicia sesion en otro cliente");
    memset(&memoria->propietario,0,sizeof(Propietario)); memoria->propietario.id=5;
    ESPERA(pedir(ELIMINAR_PROPIETARIO)==1 && strstr(memoria->mensaje,"con su cuenta"),"eliminar propietario con su cuenta");
    c=1; if(write(al_hijo[1],&c,1)!=1) printf("pipe fallo\n");
    int estado=0; waitpid(hijo,&estado,0);
    ESPERA(WIFEXITED(estado) && WEXITSTATUS(estado)==0,"la sesion de Rosa se cerro sola"); }
  memset(&memoria->propietario,0,sizeof(Propietario)); memoria->propietario.id=5;
  ESPERA(pedir(ELIMINAR_PROPIETARIO)==0,"eliminar propietario inexistente");
  ESPERA(pedir(LISTA_USUARIOS)==1 && memoria->total==4 && pedir(LISTA_PROPIETARIOS)==1 && memoria->total==3,"quedan 4 cuentas y 3 propietarios");

  /* --- admin: modificar propietarios y cuentas --- */
  { Propietario q; memset(&q,0,sizeof q); q.id=50; q.tipo=0; strcpy(q.identificador,"2024630779"); strcpy(q.nombre,"Ana"); strcpy(q.apellidos,"Ruiz");
    memoria->propietario=q; ESPERA(pedir(MODIFICAR_PROPIETARIO)==0,"modificar propietario inexistente");
    q.id=2; strcpy(q.identificador,"2024630778");
    memoria->propietario=q; ESPERA(pedir(MODIFICAR_PROPIETARIO)==1 && strstr(memoria->mensaje,"nueva boleta"),"cambiar boleta renombra la cuenta");
    strcpy(q.identificador,"2099630778"); memoria->propietario=q; ESPERA(pedir(MODIFICAR_PROPIETARIO)==0 && strstr(memoria->mensaje,"Boleta"),"boleta con año futuro rechazada"); }
  strcpy(memoria->usuario_objetivo,"2024630778"); memset(&memoria->usuario_nuevo,0,sizeof(Usuario)); memoria->usuario_nuevo.rol=ROL_USUARIO; memoria->usuario_nuevo.id_propietario=1; memoria->contrasena_nueva[0]=0;
  ESPERA(pedir(MODIFICAR_USUARIO)==0 && strstr(memoria->mensaje,"ya tiene"),"modificar cuenta hacia propietario con cuenta rechazado");
  pedir(CERRAR_SESION);

  /* --- usuarios --- */
  ENTRAR("INE999XYZ","Auto2026!"); ESPERA(pedir(INICIAR_SESION)==0,"cuenta rechazada no entra");
  ENTRAR("2024630777","Auto2026!"); ESPERA(pedir(INICIAR_SESION)==0,"boleta anterior ya no entra");
  ENTRAR("2024630778","Auto2026!"); ESPERA(pedir(INICIAR_SESION)==1 && strcmp(memoria->usuario,"2024630778")==0,"entra con la boleta nueva");
  pedir(CERRAR_SESION);
  ENTRAR("2023630001","Auto2026!"); ESPERA(pedir(INICIAR_SESION)==1 && memoria->rol==ROL_USUARIO,"José entra con su boleta ya validada");
  memset(&memoria->usuario_nuevo,0,sizeof(Usuario)); strcpy(memoria->usuario_nuevo.nombre,"jose.m"); memoria->contrasena_nueva[0]=0;
  ESPERA(pedir(ACTUALIZAR_MI_PERFIL)==0 && strstr(memoria->mensaje,"boleta"),"usuario no puede cambiar su nombre de cuenta");
  memset(&memoria->usuario_nuevo,0,sizeof(Usuario)); strcpy(memoria->contrasena_nueva,"Nueva2026!");
  ESPERA(pedir(ACTUALIZAR_MI_PERFIL)==1,"usuario cambia su contraseña");
  ESPERA(pedir(LISTA_VEHICULOS)==1 && memoria->total==1,"usuario ve solo su vehiculo");
  ESPERA(pedir(LISTA_USUARIOS)==0,"usuario no puede listar cuentas");
  Propietario yo; memset(&yo,0,sizeof yo); strcpy(yo.nombre,"Josué"); strcpy(yo.apellidos,"Muñoz"); strcpy(yo.correo,"malo@"); memoria->propietario=yo;
  ESPERA(pedir(ACTUALIZAR_DATOS_PERFIL)==0 && strstr(memoria->mensaje,"Correo"),"perfil con correo malo");
  yo.correo[0]=0; memoria->propietario=yo; ESPERA(pedir(ACTUALIZAR_DATOS_PERFIL)==1,"perfil ok");
  pedir(CERRAR_SESION);
  cliente_desconectar();
  printf("\nFALLOS: %d\n",fallos); return fallos!=0;
}
