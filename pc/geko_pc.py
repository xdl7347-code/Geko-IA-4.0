"""Puente de Geko en el PC: abre apps por voz (MCP de Xiaozhi) y conecta Telegram.
Uso:  python geko_pc.py"""
import asyncio
import json
import os
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from pathlib import Path

CONFIG_FILE = Path(__file__).with_name("config.json")
CFG = {}


def load_config():
    if not CONFIG_FILE.exists():
        sys.exit("Falta config.json: copia config.ejemplo.json como config.json y complétalo.")
    CFG.update(json.loads(CONFIG_FILE.read_text(encoding="utf-8-sig")))


def http_json(url, data=None, headers=None, timeout=20):
    body = None if data is None else json.dumps(data).encode()
    req = urllib.request.Request(url, data=body, headers={"Content-Type": "application/json", **(headers or {})})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode())


# ---------- Acciones en el PC (solo lo que está en la lista "apps") ----------
def launch(target):
    if target.startswith(("http://", "https://")):
        webbrowser.open(target)
    elif os.name == "nt":
        os.startfile(target)
    else:
        subprocess.Popen(["open" if sys.platform == "darwin" else "xdg-open", target])


def open_app(nombre):
    key = nombre.strip().lower()
    target = CFG.get("apps", {}).get(key)
    if not target:
        return f"No tengo '{nombre}' en la lista. Disponibles: {', '.join(CFG.get('apps', {}))}"
    try:
        launch(target)
    except OSError as e:
        return f"No pude abrir {nombre}: {e}"
    return f"Abriendo {nombre}"


def youtube(busqueda):
    launch("https://www.youtube.com/results?search_query=" + urllib.parse.quote_plus(busqueda))
    return f"Buscando {busqueda} en YouTube"


def spotify(busqueda):
    launch("spotify:search:" + urllib.parse.quote(busqueda))
    return f"Buscando {busqueda} en Spotify"


def web(url):
    if not url.startswith(("http://", "https://")):
        url = "https://" + url
    launch(url)
    return "Página abierta"


# ---------- Comunicación con el aparato ----------
def geko(path, data=None):
    return http_json(f"http://{CFG['geko_ip']}{path}", data, {"X-Pin": str(CFG["geko_pin"])}, timeout=8)


def geko_cmd(**command):
    try:
        return geko("/api/cmd", command)["message"]
    except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
        return f"No pude hablar con Geko ({e}). Revisa geko_ip y geko_pin."


# ---------- Telegram ----------
def tg(method, **params):
    url = f"https://api.telegram.org/bot{CFG['telegram_token']}/{method}"
    return http_json(url, params, timeout=40)["result"]


def send_telegram(texto):
    if not (CFG.get("telegram_token") and CFG.get("telegram_chat_id")):
        return "Telegram no está configurado"
    tg("sendMessage", chat_id=CFG["telegram_chat_id"], text=texto[:4000])
    return "Mensaje enviado a Telegram"


history = []


def ask_ai(texto):
    ia = CFG.get("ia", {})
    if not (ia.get("url") and ia.get("api_key") and ia.get("modelo")):
        return "Aún no hay API de IA configurada. Escribe /ayuda para ver los comandos."
    history.append({"role": "user", "content": texto})
    del history[:-12]
    system = {"role": "system", "content": "Eres Geko, un compañero de escritorio cálido y divertido. "
              "Respondes en el idioma del usuario, breve, das buenos consejos y animas a "
              "mantener contacto con otras personas."}
    try:
        r = http_json(ia["url"], {"model": ia["modelo"], "messages": [system, *history]},
                      {"Authorization": "Bearer " + ia["api_key"]}, timeout=60)
        answer = r["choices"][0]["message"]["content"]
    except (urllib.error.URLError, OSError, ValueError, KeyError, IndexError) as e:
        history.pop()
        return f"La API de IA falló: {e}"
    history.append({"role": "assistant", "content": answer})
    return answer


HELP = """Comandos de Geko:
/abrir spotify  (o escribe: geko abre spotify)
/youtube lofi
/spotify shakira
/decir texto  -> aparece en la pantalla
/alarma 06:30 Despertar
/recordar 20 Sacar la ropa
/volumen 60
/estado
/parar
Cualquier otro texto lo responde la API de IA."""


def handle_text(text):
    text = text.strip()
    low = text.lower()
    for prefix in ("geko abre ", "geko, abre "):
        if low.startswith(prefix):
            return open_app(low[len(prefix):])
    if not text.startswith("/"):
        return ask_ai(text)
    cmd, _, arg = text.partition(" ")
    cmd, arg = cmd.lower().split("@")[0], arg.strip()
    try:
        if cmd == "/abrir":
            return open_app(arg)
        if cmd == "/youtube" and arg:
            return youtube(arg)
        if cmd == "/spotify" and arg:
            return spotify(arg)
        if cmd == "/decir" and arg:
            return geko_cmd(cmd="say", text=arg)
        if cmd == "/alarma":
            hora, _, nombre = arg.partition(" ")
            h, m = map(int, hora.split(":"))
            return geko_cmd(cmd="add_alarm", hour=h, minute=m, days=0, text=nombre)
        if cmd == "/recordar":
            minutos, _, nombre = arg.partition(" ")
            return geko_cmd(cmd="add_reminder", minutes=int(minutos), text=nombre)
        if cmd == "/volumen":
            return geko_cmd(cmd="volume", value=int(arg))
        if cmd == "/parar":
            return geko_cmd(cmd="stop")
        if cmd == "/estado":
            s = geko("/api/state")
            return f"Hora {s['time']} · volumen {s['volume']}% · avisos activos: {len(s['items'])}"
    except ValueError:
        return "No entendí el formato. Mira /ayuda"
    except (urllib.error.URLError, OSError, KeyError) as e:
        return f"No pude hablar con Geko: {e}"
    return HELP


async def telegram_loop():
    if not CFG.get("telegram_token"):
        print("Telegram desactivado (sin token)")
        return
    offset = 0
    print("Telegram activo")
    while True:
        try:
            for update in await asyncio.to_thread(tg, "getUpdates", offset=offset, timeout=25):
                offset = update["update_id"] + 1
                msg = update.get("message") or {}
                chat = msg.get("chat", {}).get("id")
                text = msg.get("text")
                if not text:
                    continue
                if chat != CFG.get("telegram_chat_id"):
                    # Nadie más puede controlar tu PC
                    print(f"Mensaje de chat no autorizado. Tu chat_id es: {chat}")
                    await asyncio.to_thread(tg, "sendMessage", chat_id=chat,
                                            text=f"Chat no autorizado. Tu chat_id es {chat}")
                    continue
                answer = await asyncio.to_thread(handle_text, text)
                await asyncio.to_thread(tg, "sendMessage", chat_id=chat, text=answer[:4000])
        except Exception as e:  # el puente debe seguir vivo
            print("Telegram:", type(e).__name__, "- reintento en 5 s")
            await asyncio.sleep(5)


async def events_loop():
    """Reenvía a Telegram las alarmas que suenan en Geko."""
    last = None
    while True:
        try:
            events = (await asyncio.to_thread(geko, "/api/state"))["events"]
            newest = max((e["seq"] for e in events), default=0)
            if last is not None and newest < last:
                last = 0  # Geko se reinició
            if last is not None:
                for e in events:
                    if e["seq"] > last:
                        await asyncio.to_thread(send_telegram, "Geko: " + e["text"])
            last = newest
        except Exception:
            pass  # Geko apagado o sin configurar
        await asyncio.sleep(10)


# ---------- Herramientas que la IA de Xiaozhi puede usar (MCP) ----------
def tool(name, description, arg, func):
    schema = {"type": "object", "properties": {arg: {"type": "string"}}, "required": [arg]}
    return name, ({"name": name, "description": description, "inputSchema": schema}, arg, func)


TOOLS = dict([
    tool("pc_abrir_app", "Open an application or site on the user's computer. nombre is one of the "
         "configured names, e.g. spotify, youtube, google, chrome, calculadora.", "nombre", open_app),
    tool("pc_youtube", "Search YouTube on the user's computer.", "busqueda", youtube),
    tool("pc_spotify", "Search a song or artist in Spotify on the user's computer.", "busqueda", spotify),
    tool("pc_abrir_web", "Open a web page on the user's computer.", "url", web),
    tool("telegram_enviar", "Send a text message to the user's own Telegram.", "texto", send_telegram),
])


def handle_mcp(message):
    method, mid = message.get("method"), message.get("id")
    if mid is None:
        return None
    reply = {"jsonrpc": "2.0", "id": mid}
    if method == "initialize":
        version = message.get("params", {}).get("protocolVersion", "2024-11-05")
        reply["result"] = {"protocolVersion": version, "capabilities": {"tools": {}},
                           "serverInfo": {"name": "geko-pc", "version": "1.0"}}
    elif method == "ping":
        reply["result"] = {}
    elif method == "tools/list":
        reply["result"] = {"tools": [t[0] for t in TOOLS.values()]}
    elif method == "tools/call":
        params = message.get("params", {})
        entry = TOOLS.get(params.get("name"))
        if not entry:
            reply["error"] = {"code": -32602, "message": "Herramienta desconocida"}
        else:
            _, arg, func = entry
            try:
                text, failed = func(str(params.get("arguments", {})[arg])), False
            except Exception as e:
                text, failed = f"Error: {e}", True
            reply["result"] = {"content": [{"type": "text", "text": text}], "isError": failed}
    else:
        reply["error"] = {"code": -32601, "message": "Método no soportado"}
    return reply


async def mcp_loop():
    import websockets

    url = CFG.get("mcp_endpoint", "")
    if not url or "PEGA_AQUI" in url:
        print("Control por voz del PC desactivado (falta mcp_endpoint)")
        return
    while True:
        try:
            async with websockets.connect(url) as ws:
                print("Conectado a Xiaozhi: ya puedes decir «Geko, abre Spotify»")
                async for raw in ws:
                    reply = await asyncio.to_thread(handle_mcp, json.loads(raw))
                    if reply:
                        await ws.send(json.dumps(reply))
        except Exception as e:
            print("Xiaozhi MCP:", type(e).__name__, "- reintento en 5 s")
        await asyncio.sleep(5)


async def main():
    load_config()
    await asyncio.gather(mcp_loop(), telegram_loop(), events_loop())


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
