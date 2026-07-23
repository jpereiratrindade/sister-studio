import html
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


BASE = Path(__file__).resolve().parent
CA_FILE = BASE / "certs" / "ca.crt"
HTTPS_PORT = int(os.getenv("HTTPS_PORT", "8443"))
HTTP_PORT = int(os.getenv("CERT_HTTP_PORT", "8088"))


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/pocket-tts-local-ca.crt":
            content = CA_FILE.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "application/x-x509-ca-cert")
            self.send_header("Content-Disposition", 'attachment; filename="pocket-tts-local-ca.crt"')
            self.send_header("Content-Length", str(len(content)))
            self.end_headers()
            self.wfile.write(content)
            return

        host = self.headers.get("Host", "localhost").split(":", 1)[0]
        safe_host = html.escape(host)
        secure_url = f"https://{safe_host}:{HTTPS_PORT}"
        page = f"""<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'><title>Preparar acesso seguro</title>
<style>body{{margin:0;font-family:Arial,sans-serif;background:#eef3f8;color:#09254b}}main{{max-width:720px;margin:8vh auto;padding:36px;background:#fff;border:1px solid #d9e5ed;border-radius:14px;box-shadow:0 20px 55px #09254b22}}.tag{{color:#168f8c;font-size:12px;font-weight:800;letter-spacing:.12em}}h1{{margin:9px 0 12px}}p,li{{line-height:1.6;color:#526a80}}a{{display:inline-block;margin:12px 8px 0 0;padding:13px 18px;border-radius:8px;background:#168f8c;color:#fff;text-decoration:none;font-weight:700}}a.secondary{{background:#09254b}}code{{background:#edf3f7;padding:3px 6px;border-radius:5px}}</style></head>
<body><main><span class='tag'>ACESSO INICIAL</span><h1>Preparar conexão segura</h1>
<p>O microfone só funciona em HTTPS. Instale uma vez a autoridade local deste estúdio:</p>
<ol><li>Baixe o certificado abaixo.</li><li>No Firefox, abra <b>Configurações → Privacidade e Segurança → Certificados → Ver certificados → Autoridades → Importar</b>.</li><li>Selecione o arquivo e marque a confiança para identificar sites.</li><li>Feche e reabra o Firefox; depois abra o estúdio seguro.</li></ol>
<a href='/pocket-tts-local-ca.crt'>1. Baixar certificado</a><a class='secondary' href='{secure_url}'>2. Abrir estúdio HTTPS</a>
<p><small>Servidor seguro: <code>{secure_url}</code></small></p></main></body></html>""".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(page)))
        self.end_headers()
        self.wfile.write(page)

    def log_message(self, format, *args):
        return


if __name__ == "__main__":
    ThreadingHTTPServer(("0.0.0.0", HTTP_PORT), Handler).serve_forever()
