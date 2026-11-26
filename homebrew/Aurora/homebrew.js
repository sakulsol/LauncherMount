// Entrada de Aurora en el Homebrew Launcher de websrv.
// Lanza aurora.elf sin quedarse leyendo su salida (pipe=0): así el navegador
// no se queda esperando ni muestra "Load failed" mientras Aurora está abierto.
//
// Apertura directa: si existe /data/aurora/direct (se activa en Aurora, Opciones →
// "Abrir desde Homebrew Launcher"), Aurora se abre en cuanto se carga esta lista,
// sin tener que elegirla.
async function main() {
    const CWD = window.workingDir;

    async function launch() {
        const params = new URLSearchParams({
            pipe: '0',
            daemon: '0',
            path: CWD + '/aurora.elf',
            cwd: CWD,
            env: 'TMPDIR=/user/temp'
        });
        await fetch(baseURL + '/hbldr?' + params.toString());
        return true;
    }

    try {
        const last = Number(sessionStorage.getItem('aurora-direct') || 0);
        if (Date.now() - last > 20000) {               // evita bucles si algo falla
            const r = await fetch(baseURL + '/fs/data/aurora/direct', { method: 'HEAD' });
            if (r.ok) {
                sessionStorage.setItem('aurora-direct', String(Date.now()));
                launch();
            }
        }
    } catch (e) { /* sin apertura directa */ }

    return {
        mainText: 'Aurora',
        secondaryText: 'Launcher',
        onclick: launch
    };
}
