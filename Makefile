# Makefile del Sistema de Control Vehicular
#   make          compila servidor y cliente
#   make prueba   compila la prueba automática del servidor (pruebas/)
#   make clean    borra los ejecutables

CC = gcc
CFLAGS = -O2 -Wall -Wextra -Wpedantic -Werror -std=c11 -D_GNU_SOURCE -pthread
LDLIBS_SERVER = -lrt -lcrypt
LDLIBS_CLIENT = -lrt -lncursesw

.PHONY: all clean prueba

all: servidor cliente

servidor: servidor.c archivos.c memoria.c comun.c archivos.h memoria.h comun.h
	$(CC) $(CFLAGS) -o $@ servidor.c archivos.c memoria.c comun.c $(LDLIBS_SERVER)

cliente: cliente.c memoria.c comun.c memoria.h comun.h
	$(CC) $(CFLAGS) -o $@ cliente.c memoria.c comun.c $(LDLIBS_CLIENT)

prueba: pruebas/prueba_servidor.c memoria.c comun.c memoria.h comun.h
	$(CC) $(CFLAGS) -o pruebas/prueba_servidor pruebas/prueba_servidor.c memoria.c comun.c -lrt

clean:
	rm -f servidor cliente pruebas/prueba_servidor
