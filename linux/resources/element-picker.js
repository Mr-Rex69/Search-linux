// Body for webkit_web_view_call_async_javascript_function, in an isolated world.
// Only a selector leaves this world. Never copy a field value or page text.
globalThis.searchPicker?.cancel();
return new Promise(resolve => {
    const box = document.createElement("div");
    box.setAttribute("aria-hidden", "true");
    box.style.cssText =
        "position:fixed!important;pointer-events:none!important;z-index:2147483647!important;" +
        "background:rgba(56,126,246,.15)!important;outline:2px solid #387ef6!important;" +
        "border-radius:4px!important;left:0;top:0;width:0;height:0";
    document.documentElement.append(box);
    const listeners = new AbortController();
    const listen = (type, fn) => window.addEventListener(type, fn,
        {capture: true, signal: listeners.signal});
    let target;
    let start;
    const eligible = el => el && el !== box && el !== document.body &&
        el !== document.documentElement && el instanceof Element && el.isConnected;
    const unique = (css, el) => {
        try {
            const matches = document.querySelectorAll(css);
            return matches.length === 1 && matches[0] === el;
        } catch {
            return false;
        }
    };
    function selector(el) {
        let path = "";
        for (let node = el; eligible(node); node = node.parentElement) {
            const tag = node.localName;
            if (!/^[a-z][a-z0-9-]*$/i.test(tag)) return "";
            if (/^[a-z_][\w-]{0,80}$/i.test(node.id)) {
                const byId = "#" + node.id + path;
                if (unique(byId, el)) return byId;
            }
            const classes = Array.from(node.classList).filter(c =>
                /^[a-z_][\w-]{0,55}$/i.test(c)).slice(0, 3);
            let part = tag + classes.map(c => "." + c).join("");
            if (classes.length && unique(part + path, el)) return part + path;
            const siblings = Array.from(node.parentElement?.children || [])
                .filter(child => child.localName === tag && child !== box);
            if (siblings.length > 1) part += ":nth-of-type(" + (siblings.indexOf(node) + 1) + ")";
            path = " > " + part + path;
            if (path.length > 500) break;
        }
        const css = "body" + path;
        return unique(css, el) && css !== "body" ? css : "";
    }
    function paint(el) {
        target = eligible(el) ? el : null;
        box.hidden = !target;
        if (!target) return;
        const rect = target.getBoundingClientRect();
        for (const key of ["top", "left", "width", "height"])
            box.style.setProperty(key, rect[key] + "px", "important");
    }
    function finish(value) {
        listeners.abort();
        box.remove();
        delete globalThis.searchPicker;
        resolve(value);
    }
    function accept() {
        if (eligible(target)) finish(selector(target));
    }
    const stop = event => {
        event.preventDefault();
        event.stopImmediatePropagation();
    };
    listen("pointermove", event => {
        if (!event.isTrusted) return;
        start = event.target;
        paint(start);
    });
    for (const type of ["pointerdown", "pointerup", "mousedown", "mouseup"])
        listen(type, event => { if (event.isTrusted) stop(event); });
    listen("click", event => {
        if (!event.isTrusted) return;
        stop(event);
        if (!target) paint(event.target);
        accept();
    });
    listen("keydown", event => {
        if (!event.isTrusted) return;
        if (event.key === "Escape") { stop(event); finish(""); }
        else if (event.key === "Enter") { stop(event); accept(); }
        else if (event.key === "ArrowUp" && eligible(target?.parentElement)) {
            stop(event);
            paint(target.parentElement);
        } else if (event.key === "ArrowDown" && eligible(start)) {
            stop(event);
            paint(start);
        }
    });
    listen("scroll", () => paint(target));
    listen("resize", () => paint(target));
    listen("pagehide", () => finish(""));
    globalThis.searchPicker = {cancel: () => finish(""), paint, accept};
});
