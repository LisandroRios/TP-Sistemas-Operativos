#!/usr/bin/env python3
"""
Mock Kernel Scheduler — para testear el módulo CPU en aislamiento.

Simula el mínimo protocolo necesario:
  1. Conecta a Kernel Memory y crea el proceso de prueba
  2. Escucha en el puerto del scheduler para que la CPU se conecte
  3. Despacha el proceso a la CPU
  4. Recibe el resultado (CPU_PROCESO_DESALOJADO) y lo muestra

Protocolo basado en utils.h del proyecto.
Uso:
    python3 mock_scheduler.py
"""

import socket
import struct
import threading
import sys

# ── Constantes (de utils.h) ───────────────────────────────────────────────────
# t_op_code (primer enum)
HANDSHAKE_CPU               = 0
HANDSHAKE_KERNEL_SCHEDULER  = 4
NUEVO_MEMORY_STICK          = 6

# op_code (segundo enum)
SCHED_DESPACHAR_PROCESO     = 0
CPU_PROCESO_DESALOJADO      = 1
CPU_SYSCALL_IO              = 2
SCHED_CREAR_PROCESO         = 4
RESP_OK                     = 29
RESP_ERROR                  = 30

# ── Config ────────────────────────────────────────────────────────────────────
KM_HOST     = "127.0.0.1"
KM_PORT     = 8001
LISTEN_PORT = 8002
PID_TEST    = 1
SCRIPT_PATH = "prueba.txt"   # relativo al scripts_basepath de KM (/home/utnso/scripts)

# ── Helpers de protocolo (espejo de utils.c) ──────────────────────────────────
def recv_exact(sock, n):
    data = b''
    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise ConnectionError("Conexión cerrada inesperadamente")
        data += chunk
    return data

def send_int(sock, v):   sock.sendall(struct.pack('<i', v))
def recv_int(sock):      return struct.unpack('<i', recv_exact(sock, 4))[0]
def send_u32(sock, v):   sock.sendall(struct.pack('<I', v))
def recv_u32(sock):      return struct.unpack('<I', recv_exact(sock, 4))[0]

def send_string(sock, s):
    """enviar_string de utils.c: 4 bytes largo + bytes + null."""
    enc = s.encode('utf-8') + b'\x00'
    send_int(sock, len(enc))
    sock.sendall(enc)

def recv_string(sock):
    """recibir_string de utils.c."""
    largo = recv_int(sock)
    return recv_exact(sock, largo).decode('utf-8').rstrip('\x00')

# op_code y t_op_code se serializan igual (int de 4 bytes)
send_opcode = send_int
recv_opcode = recv_int

# ── Conexión con Kernel Memory ────────────────────────────────────────────────
def conectar_y_crear_proceso():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.connect((KM_HOST, KM_PORT))
    print(f"[Mock-Sched] Conectado a Kernel Memory {KM_HOST}:{KM_PORT}")

    # Handshake como scheduler
    send_int(sock, HANDSHAKE_KERNEL_SCHEDULER)

    # Crear proceso de prueba
    send_opcode(sock, SCHED_CREAR_PROCESO)
    send_int(sock, PID_TEST)
    send_string(sock, SCRIPT_PATH)
    print(f"[Mock-Sched] SCHED_CREAR_PROCESO enviado → PID={PID_TEST}, script='{SCRIPT_PATH}'")

    resp = recv_opcode(sock)
    if resp == RESP_OK:
        print(f"[Mock-Sched] ✓ Proceso PID={PID_TEST} creado en KM")
    else:
        print(f"[Mock-Sched] ✗ KM respondió {resp} (esperaba RESP_OK={RESP_OK})")
        sys.exit(1)

    return sock  # mantener abierto: KM espera más ops del scheduler en este socket

def km_keepalive(sock):
    """Hilo que mantiene viva la conexión con KM sin hacer nada más."""
    try:
        while True:
            data = sock.recv(4)
            if not data:
                print("[Mock-Sched] KM cerró la conexión")
                break
            op = struct.unpack('<i', data)[0]
            print(f"[Mock-Sched] Mensaje de KM: op={op}")
    except Exception as e:
        print(f"[Mock-Sched] Conexión con KM: {e}")

# ── Atender una CPU ───────────────────────────────────────────────────────────
def manejar_cpu(conn, addr):
    print(f"\n[Mock-Sched] CPU conectada desde {addr}")

    # 1) Recibir handshake HANDSHAKE_CPU
    hs = recv_int(conn)
    if hs != HANDSHAKE_CPU:
        print(f"[Mock-Sched] ✗ Handshake inesperado: {hs}")
        conn.close()
        return
    print(f"[Mock-Sched] ✓ Handshake CPU recibido")

    # 2) Enviar ID asignado (uint32_t)
    cpu_id = 1
    send_u32(conn, cpu_id)
    print(f"[Mock-Sched] ID={cpu_id} asignado a la CPU")

    # 3) Despachar proceso
    print(f"[Mock-Sched] → Despachando PID={PID_TEST} a la CPU...")
    send_opcode(conn, SCHED_DESPACHAR_PROCESO)
    send_u32(conn, PID_TEST)

    # 4) Esperar resultado de la CPU
    print(f"[Mock-Sched] Esperando respuesta de la CPU (puede tardar por RETARDO_RESPUESTA)...")
    try:
        while True:
            op = recv_opcode(conn)
            print(f"\n[Mock-Sched] ← CPU envió op_code={op}")

            if op == CPU_PROCESO_DESALOJADO:
                pid_ret = recv_int(conn)
                print(f"[Mock-Sched] CPU_PROCESO_DESALOJADO — PID={pid_ret}")
                # Leer parámetros hasta centinela ""
                params = []
                while True:
                    s = recv_string(conn)
                    if s == "":
                        break
                    params.append(s)
                if params:
                    print(f"[Mock-Sched] Parámetros recibidos: {params}")
                print("\n[Mock-Sched] ✓ ¡TEST EXITOSO! El proceso finalizó correctamente.")
                break

            elif op == CPU_SYSCALL_IO:
                pid_ret = recv_int(conn)
                params = []
                while True:
                    s = recv_string(conn)
                    if s == "":
                        break
                    params.append(s)
                print(f"[Mock-Sched] CPU_SYSCALL_IO — PID={pid_ret}, params={params}")
                print("[Mock-Sched] (mock no implementa IO — cerrando)")
                break

            else:
                print(f"[Mock-Sched] op_code desconocido: {op} — cerrando")
                break

    except Exception as e:
        print(f"[Mock-Sched] Error leyendo de CPU: {e}")
    finally:
        conn.close()
        print("[Mock-Sched] Conexión con CPU cerrada.")

# ── Servidor para CPUs ────────────────────────────────────────────────────────
def servidor_cpu():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('0.0.0.0', LISTEN_PORT))
    srv.listen(5)
    print(f"[Mock-Sched] Escuchando CPUs en puerto {LISTEN_PORT}")
    while True:
        conn, addr = srv.accept()
        t = threading.Thread(target=manejar_cpu, args=(conn, addr), daemon=True)
        t.start()

# ── Main ──────────────────────────────────────────────────────────────────────
if __name__ == "__main__":
    print("=" * 60)
    print("  Mock Kernel Scheduler — Test del módulo CPU")
    print(f"  KM: {KM_HOST}:{KM_PORT}  |  CPU listen: {LISTEN_PORT}")
    print(f"  Script: /home/utnso/scripts/{SCRIPT_PATH}")
    print("=" * 60 + "\n")

    sock_km = conectar_y_crear_proceso()

    t = threading.Thread(target=km_keepalive, args=(sock_km,), daemon=True)
    t.start()

    servidor_cpu()  # bloquea hasta Ctrl+C
