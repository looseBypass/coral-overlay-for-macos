# Coral Overlay

Una tabella dentro Minecraft con le statistiche BedWars di CoralMC di chi è nella tua partita: livello, FKDR, percentuale di vittorie e altre dodici colonne.

Questo è il sorgente della libreria nativa (DLL su Windows a 64 bit, Universal `.dylib` `arm64`/`x86_64` su macOS). Funziona con:

- Minecraft 1.7.10 e 1.8.9;
- dalla 1.14.4 in poi, vanilla, Fabric, Quilt e NeoForge dalla 1.20.5.

Dalla 1.14.4 in poi il supporto è nuovo: è stato provato fuori dal gioco, con classi finte che usano i nomi veri di ogni versione. Se qualcosa non va, scrivilo su Discord e allega il log (`%LOCALAPPDATA%\CoralOverlay\overlay.log` su Windows, `~/Library/Application Support/CoralOverlay/overlay.log` su macOS).

Non funzionano le versioni dalla 1.9 alla 1.14.3, Forge dalla 1.14.4 alla 1.20.4 e Bedrock. L'overlay disegna in OpenGL: se Minecraft usa Vulkan, predefinito dalla 26.4, scegli Opzioni video > API grafica > Preferisci OpenGL e riavvia il gioco.

## Comandi

- `F6` mostra e nasconde la tabella. Il tasto si cambia dal menu.
- `.` apre il menu, dove scegli colonne, colori, soglie e grandezza.
- Generale > Togli scarica la DLL e lascia aperto il gioco.

## Compilare

### Windows

Serve Visual Studio 2026 con lo sviluppo di applicazioni desktop in C++.

```
msbuild CoralOverlay.slnx /p:Configuration=Release /p:Platform=x64
```

La DLL esce in `x64/Release/CoralOverlay.dll`.

### macOS

Servono Xcode Command Line Tools e CMake:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Esce un binario universale (`arm64` + `x86_64`, compatibile sia con Java nativo Apple Silicon sia con Java 8 Intel sotto Rosetta 2) in `build/libCoralOverlay.dylib`.

Per caricarlo in Minecraft su macOS puoi scegliere uno dei due modi:

1. **All'avvio dal launcher (consigliato):** aggiungi agli argomenti JVM del profilo:
   ```
   -agentpath:/percorso/completo/build/libCoralOverlay.dylib
   ```
2. **A gioco già aperto:** esegui `./attach.sh` (oppure `./attach.sh <PID>`), che usa l'Attach API / `jcmd` della JVM senza bisogno di disattivare SIP. *(Se il tuo client usa `-XX:+DisableAttachMechanism`, usa `-agentpath:` all'avvio.)*

## Come funziona

- `render_hook` sostituisce `SwapBuffers` su Windows o `-[NSOpenGLContext flushBuffer]` su macOS e disegna prima di ogni fotogramma.
- `game` trova le classi di Minecraft con JVMTI e legge la tab list su 1.7.10 e 1.8.9, `modern` fa lo stesso dalla 1.14.4.
- `mappings` traduce i nomi delle classi. Al primo avvio scarica quelli della tua versione da Mojang e li salva in `%LOCALAPPDATA%\CoralOverlay` (Windows) o `~/Library/Application Support/CoralOverlay` (macOS). Dalla 26.1 non servono.
- `name_tag` ricava grado e colore da come il server scrive i nomi.
- `coral_stats` chiede le statistiche a `https://www.coralmc.it/api/v1/stats/bedwars/<nome>`.
- `overlay`, `menu` e `draw` disegnano tabella e menu in OpenGL, con uno shader dalla 1.17.
- `config` salva le impostazioni in `%LOCALAPPDATA%\CoralOverlay\config.txt` (Windows) o `~/Library/Application Support/CoralOverlay/config.txt` (macOS).

## Licenza

MIT, vedi [LICENSE](LICENSE). Gli header in `include/` vengono da OpenJDK e mantengono la loro licenza, GPL 2 con Classpath Exception.

## Contatti

Il progetto originale appartiene a @9u70 su discord questa versione per macos e un rework fatto da @looseBypass su discord. Per maggiori info [entra nel server](https://discord.gg/FmuA6Gy36y). 

Progetto indipendente, non affiliato a CoralMC, Mojang o Microsoft.
