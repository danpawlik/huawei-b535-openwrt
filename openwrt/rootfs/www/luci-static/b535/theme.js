(() => {
    const media = window.matchMedia('(prefers-color-scheme: dark)');
    const key = 'luci-b535-color';
    const root = document.documentElement;
    let preference;
    let toggle;

    try {
        preference = localStorage.getItem(key);
    } catch {
        // The system preference is available when storage is disabled.
    }

    function update() {
        const dark = preference === 'dark' || (preference !== 'light' && media.matches);
        root.dataset.darkmode = String(dark);
        toggle?.setAttribute('aria-pressed', String(dark));
    }

    update();
    media.addEventListener('change', update);
    document.addEventListener('DOMContentLoaded', () => {
        toggle = document.querySelector('.b535-color');
        if (!toggle) return;

        update();
        toggle.addEventListener('click', () => {
            preference = root.dataset.darkmode === 'true' ? 'light' : 'dark';
            try {
                localStorage.setItem(key, preference);
            } catch {
                // Keep the current page usable when storage is disabled.
            }
            update();
        });
    });
})();
