// Entrada de LauncherMount en el Homebrew Launcher de websrv.
// Lanza launchermount.elf sin quedarse leyendo su salida (pipe=0): así el navegador
// no se queda esperando ni muestra "Load failed" mientras LauncherMount está abierto.
//
// Apertura directa: si existe /data/launchermount/direct (se activa en LauncherMount, Opciones →
// "Abrir desde Homebrew Launcher"), LauncherMount se abre en cuanto se carga esta lista,
// sin tener que elegirla.
async function main() {
    const CWD = window.workingDir;

    async function launch() {
        const params = new URLSearchParams({
            pipe: '0',
            daemon: '0',
            path: CWD + '/launchermount.elf',
            cwd: CWD,
            env: 'TMPDIR=/user/temp'
        });
        await fetch(baseURL + '/hbldr?' + params.toString());
        return true;
    }

    // main() corre en un iframe aislado: ahí sessionStorage no está disponible.
    try {
        const r = await fetch(baseURL + '/fs/data/launchermount/direct', { cache: 'no-store' });
        if (r.ok) launch();
    } catch (e) { /* sin apertura directa */ }

    return {
        mainText: 'LauncherMount',
        secondaryText: 'Launcher',
        onclick: launch
    };
}
