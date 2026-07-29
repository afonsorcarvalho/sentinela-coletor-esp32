"""Escuta o que o coletor publica e mostra cada mensagem.

Uso: python tools/mqtt_espia.py [192.168.0.211] [segundos] [topico]

Existe porque ver o coletor dizer "publiquei" nao prova nada: prova-se do outro
lado do fio. Mostra tambem as mensagens RETIDAS que ja estavam no broker antes
de isto arrancar — e por isso que o status e o LWT aparecem logo no inicio, e e
justamente o que se quer verificar neles.

Requer paho-mqtt (ja existe no penv do PlatformIO):
  & "$env:USERPROFILE\\.platformio\\penv\\Scripts\\python.exe" tools/mqtt_espia.py
"""
import sys
import time

import paho.mqtt.client as mqtt

host = sys.argv[1] if len(sys.argv) > 1 else "192.168.0.211"
segundos = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0
topico = sys.argv[3] if len(sys.argv) > 3 else "sentinela/#"

contagem = {}


def ao_ligar(cliente, _dados, _flags, rc, *_):
    if rc != 0:
        raise SystemExit(f"broker recusou a ligacao (rc={rc})")
    print(f"ligado a {host}; a escutar {topico} durante {segundos:.0f} s\n")
    cliente.subscribe(topico, qos=1)


def ao_receber(_cliente, _dados, msg):
    # O retido chega no instante da subscricao; marcar para nao se confundir com
    # trafego novo, que e a diferenca entre "esta vivo" e "esteve vivo um dia".
    marca = "RET" if msg.retain else "   "
    corpo = msg.payload.decode("utf-8", "replace")
    print(f"[{marca}] {msg.topic}\n        {corpo}")
    contagem[msg.topic] = contagem.get(msg.topic, 0) + 1


cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
cliente.on_connect = ao_ligar
cliente.on_message = ao_receber
cliente.connect(host, 1883, 60)
cliente.loop_start()
time.sleep(segundos)
cliente.loop_stop()

print(f"\n--- {sum(contagem.values())} mensagens em {len(contagem)} topicos ---")
for t in sorted(contagem):
    print(f"{contagem[t]:4d}  {t}")
if not contagem:
    print("NADA. O coletor nao publicou, ou publicou noutro topico.")
