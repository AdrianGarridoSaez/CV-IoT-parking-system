<!doctype html>
<html lang="es">

<head>
  <meta charset="utf-8">
  <title>Práctica 1 - Inyección de contenido</title>
  <meta name="viewport" content="width=device-width, initial-scale=1">

  <style>
    :root {
      --bg-color: #f5f5f7;
      --card-bg: #ffffff;
      --accent: #2563eb;
      --accent-soft: #dbeafe;
      --text-main: #111827;
      --text-soft: #4b5563;
      --border-soft: #e5e7eb;
      --font-main: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
    }

    * {
      box-sizing: border-box;
    }

    body {
      margin: 0;
      font-family: var(--font-main);
      background: radial-gradient(circle at top left, #e0f2fe 0, var(--bg-color) 45%, #ede9fe 100%);
      color: var(--text-main);
      display: flex;
      min-height: 100vh;
      align-items: center;
      justify-content: center;
    }

    .page {
      max-width: 880px;
      width: 100%;
      padding: 2.5rem 1.5rem;
    }

    .card {
      background: var(--card-bg);
      border-radius: 18px;
      border: 1px solid var(--border-soft);
      box-shadow:
        0 18px 45px rgba(15, 23, 42, 0.08),
        0 0 0 1px rgba(255, 255, 255, 0.9);
      padding: 2.5rem 2.25rem;
    }

    header {
      margin-bottom: 2rem;
    }

    .badge {
      display: inline-flex;
      align-items: center;
      gap: 0.4rem;
      padding: 0.2rem 0.7rem;
      border-radius: 999px;
      background: var(--accent-soft);
      color: var(--accent);
      font-size: 0.78rem;
      letter-spacing: 0.04em;
      text-transform: uppercase;
      font-weight: 600;
    }

    .badge-dot {
      width: 7px;
      height: 7px;
      border-radius: 999px;
      background: var(--accent);
      box-shadow: 0 0 0 4px rgba(37, 99, 235, 0.18);
    }

    h1 {
      margin: 0.8rem 0 0.4rem;
      font-size: 1.9rem;
      letter-spacing: -0.03em;
    }

    .subtitle {
      margin: 0;
      font-size: 0.98rem;
      color: var(--text-soft);
      max-width: 36rem;
      line-height: 1.5;
    }

    .layout {
      display: grid;
      grid-template-columns: minmax(0, 2fr) minmax(0, 1.25fr);
      gap: 2rem;
      margin-top: 2rem;
    }

    .section-title {
      font-size: 0.85rem;
      letter-spacing: 0.12em;
      text-transform: uppercase;
      color: var(--text-soft);
      margin-bottom: 0.8rem;
      font-weight: 600;
    }

    .step-list {
      list-style: none;
      margin: 0;
      padding: 0;
    }

    .step {
      display: flex;
      gap: 0.9rem;
      padding: 0.7rem 0;
    }

    .step+.step {
      border-top: 1px dashed var(--border-soft);
    }

    .step-number {
      flex-shrink: 0;
      width: 1.4rem;
      height: 1.4rem;
      border-radius: 999px;
      border: 1px solid var(--accent-soft);
      color: var(--accent);
      display: flex;
      align-items: center;
      justify-content: center;
      font-size: 0.8rem;
      font-weight: 600;
      background: linear-gradient(135deg, #eff6ff, #f5f3ff);
    }

    .step-content-title {
      font-size: 0.95rem;
      font-weight: 600;
      margin-bottom: 0.1rem;
    }

    .step-content-text {
      font-size: 0.9rem;
      color: var(--text-soft);
      line-height: 1.45;
    }

    .panel {
      border-radius: 14px;
      border: 1px dashed var(--border-soft);
      background: linear-gradient(145deg, #f9fafb, #eff6ff);
      padding: 1rem 1.15rem;
      font-size: 0.86rem;
    }

    .panel-title {
      font-weight: 600;
      margin-bottom: 0.4rem;
    }

    code {
      font-family: "JetBrains Mono", ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, "Liberation Mono", "Courier New", monospace;
      font-size: 0.82rem;
      background: rgba(15, 23, 42, 0.04);
      padding: 0.1rem 0.4rem;
      border-radius: 4px;
    }

    .code-block {
      margin-top: 0.4rem;
      padding: 0.6rem 0.7rem;
      border-radius: 8px;
      background: rgba(15, 23, 42, 0.03);
      overflow-x: auto;
      line-height: 1.5;
    }

    .hint {
      margin-top: 0.75rem;
      display: inline-flex;
      align-items: center;
      gap: 0.4rem;
      padding: 0.2rem 0.65rem;
      border-radius: 999px;
      background: rgba(15, 23, 42, 0.03);
      color: var(--text-soft);
    }

    .hint-dot {
      width: 6px;
      height: 6px;
      border-radius: 999px;
      background: #22c55e;
    }

    footer {
      margin-top: 2.2rem;
      font-size: 0.8rem;
      color: var(--text-soft);
      display: flex;
      justify-content: space-between;
      gap: 1rem;
      flex-wrap: wrap;
    }

    @media (max-width: 720px) {
      .card {
        padding: 1.8rem 1.4rem 1.7rem;
      }

      h1 {
        font-size: 1.6rem;
      }

      .layout {
        grid-template-columns: minmax(0, 1fr);
      }
    }
  </style>
</head>

<body>
  <main class="page">
    <section class="card">
      <header>
        <div class="badge">
          <span class="badge-dot"></span>
          Práctica 1 · Docker
        </div>
        <h1>Inyección de contenido</h1>
        <p class="subtitle">
          Página de ejemplo para mostrar cómo se inyecta contenido en un contenedor Nginx
          utilizando <strong>bind mounts</strong> en Docker.
        </p>
      </header>

      <div class="layout">
        <div>
          <div class="section-title">Qué vas a hacer</div>
          <ul class="step-list">
            <li class="step">
              <div class="step-number">1</div>
              <div>
                <div class="step-content-title">Arrancar el contenedor</div>
                <p class="step-content-text">
                  Ejecuta un contenedor Nginx que exponga esta página en tu navegador.
                  Asegúrate de poder acceder a ella desde <code>http://localhost:8080</code>.
                </p>
              </div>
            </li>
            <li class="step">
              <div class="step-number">2</div>
              <div>
                <div class="step-content-title">Montar esta página con bind mount</div>
                <p class="step-content-text">
                  Asocia este fichero <code>index.html</code> de tu máquina con el
                  directorio de contenido estático del contenedor para poder modificarlo en vivo.
                </p>
              </div>
            </li>
            <li class="step">
              <div class="step-number">3</div>
              <div>
                <div class="step-content-title">Modifica y observa cómo cambia la página web</div>
                <p class="step-content-text">
                  Cambia el título, añade un párrafo o modifica un color.
                  Guarda el fichero y observa cómo el cambio se refleja inmediatamente en el navegador.
                </p>
              </div>
            </li>
          </ul>
        </div>

        <aside>
          <div class="section-title">Punto de partida</div>
          <div class="panel">
            <div class="panel-title">Ejemplo de ejecución con bind mount</div>
            <p>
              Desde el directorio donde tengas este <code>index.html</code>:
            </p>
            <div class="code-block">
              <code>
                docker run --rm -p 8080:80 \<br>
                &nbsp;&nbsp;-v $(pwd)/index.html:/usr/share/nginx/html/index.html \<br>
                &nbsp;&nbsp;nginx:alpine
              </code>
            </div>
            <div class="hint">
              <span class="hint-dot"></span>
              Pruébalo: modifica una palabra de esta página y recarga el navegador.
            </div>
          </div>
        </aside>
      </div>

      <footer>
        <span>Tenologías de Internet</span>
        <span>Máster Universitario en Ingeniería de Telecomunicación (MUIT)</span>
        <span>Universidad de Alcalá</span>
      </footer>
    </section>
  </main>
</body>

</html>