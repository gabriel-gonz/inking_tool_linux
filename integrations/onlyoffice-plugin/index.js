(() => {
  "use strict";
  const slideElement = document.getElementById("slide");
  const detailElement = document.getElementById("detail");
  let eventCount = 0;
  let eventMode = "not-registered";
  let requestInProgress = false;
  let pendingIndex = null;
  let inSlideShow = false;
  let lastState = null;
  let slideAspect = 0;
  let rectPath = null;
  let nextRectSearch = 0;
  let lastRect = "";
  let lastSent = 0;
  let jobInProgress = false;
  const BRIDGE = "http://127.0.0.1:17643";
  const TOKEN = "mint-ink-onlyoffice-slide-sync-v1";
  function showStatus(message) { detailElement.textContent = message; }
  function documentTitle() {
    return String((window.Asc.plugin.info && window.Asc.plugin.info.documentTitle) || "");
  }

  function asSlideRect(value) {
    if (!value || typeof value !== "object") return null;
    const { left, top, right, bottom } = value;
    if (![left, top, right, bottom].every(Number.isFinite)) return null;
    const width = right - left, height = bottom - top;
    if (width < 100 || height < 50 || !slideAspect) return null;
    return Math.abs(width / height / slideAspect - 1) < 0.02 ? { left, top, width, height } : null;
  }

  // La API no expone dónde dibuja el editor la diapositiva y sus propiedades
  // están minificadas: se busca por su forma (left/top/right/bottom con la
  // proporción de la diapositiva). Si hay dudas no se informa ninguna.
  function findRectPath(editor) {
    const seen = new Set();
    const queue = [[editor, []]];
    const found = [];
    while (queue.length && seen.size < 60000) {
      const [object, path] = queue.shift();
      if (seen.has(object)) continue;
      seen.add(object);
      if (asSlideRect(object)) { found.push([path, asSlideRect(object)]); continue; }
      if (path.length >= 4) continue;
      let keys;
      try { keys = Object.keys(object); } catch (e) { continue; }
      if (keys.length > 3000) continue;
      for (const key of keys) {
        let value = null;
        try { value = object[key]; } catch (e) { continue; }
        // Las listas contienen las miniaturas, que tienen la misma proporción.
        if (value && typeof value === "object" && !Array.isArray(value)) {
          queue.push([value, path.concat(key)]);
        }
      }
    }
    if (!found.length) return null;
    const same = found.every(([, r]) => ["left", "top", "width", "height"]
      .every((k) => Math.abs(r[k] - found[0][1][k]) < 1));
    return same ? found[0][0] : null;
  }

  // Rectángulo de la diapositiva en píxeles de pantalla: "x,y,ancho,alto".
  function readSlideRect() {
    try {
      const host = window.parent;
      const canvas = host.document.getElementById("id_viewer");
      if (!canvas || !host.editor) return "";
      const read = () => rectPath && asSlideRect(
        rectPath.reduce((value, key) => value && value[key], host.editor));
      let rect = read();
      if (!rect && Date.now() >= nextRectSearch) {
        nextRectSearch = Date.now() + 3000;
        rectPath = findRectPath(host.editor);
        rect = read();
      }
      if (!rect) return "";
      const area = canvas.getBoundingClientRect();
      let x = area.left + rect.left;
      let y = area.top + rect.top;
      for (let frame = host; frame !== frame.parent; frame = frame.parent) {
        if (!frame.frameElement) break;
        const offset = frame.frameElement.getBoundingClientRect();
        x += offset.left; y += offset.top;
      }
      const ratio = host.devicePixelRatio || 1;
      // screenX/screenY ya vienen en píxeles físicos; el resto, en píxeles CSS.
      return [host.screenX + x * ratio, host.screenY + y * ratio,
        rect.width * ratio, rect.height * ratio].map((v) => v.toFixed(2)).join(",");
    } catch (e) {
      return "";
    }
  }

  function stateUrl(state) {
    lastRect = readSlideRect();
    lastSent = Date.now();
    return BRIDGE + "/slide?index=" + state.index +
      "&ids=" + state.slideIds.map((id) => encodeURIComponent(id)).join(",") +
      "&token=" + TOKEN + (inSlideShow ? "&show=1" : "") +
      "&title=" + encodeURIComponent(documentTitle()) + "&rect=" + lastRect;
  }

  function checkForJob(response) {
    response.text().then((body) => { if (body === "ink-job") takeJob(); }).catch(() => {});
  }

  function finishJob(id, result) {
    jobInProgress = false;
    const ok = Boolean(result && result.ok);
    const message = result && result.message ? String(result.message) : "";
    showStatus(ok ? "Trazos insertados en la presentación." : "No se insertaron los trazos: " + message);
    return fetch(BRIDGE + "/ink-result?token=" + TOKEN + "&id=" + encodeURIComponent(id) +
      "&ok=" + (ok ? "1" : "0") + "&message=" + encodeURIComponent(message.slice(0, 400)),
      { method: "GET", mode: "cors", cache: "no-store" }).catch(() => {});
  }

  // Mint Ink deja un encargo con los trazos; aquí se insertan como imágenes
  // en la presentación abierta y se pide al editor que la guarde.
  function takeJob() {
    if (jobInProgress) return;
    jobInProgress = true;
    fetch(BRIDGE + "/ink-job?token=" + TOKEN + "&title=" + encodeURIComponent(documentTitle()),
      { method: "GET", mode: "cors", cache: "no-store" })
      .then((response) => (response.ok ? response.json() : null))
      .then((job) => {
        if (!job) { jobInProgress = false; return; }
        // Mientras proyecta, ONLYOFFICE aplaza las ediciones sin avisar.
        if (inSlideShow) {
          finishJob(job.id, { ok: false, message: "Sal de la presentación para guardar los trazos." });
          return;
        }
        runEditorCommand(job, (result) => {
          if (!result || !result.ok) { finishJob(job.id, result); return; }
          window.Asc.plugin.callCommand(function () { Api.Save(); }, false, false,
            function () { finishJob(job.id, result); });
        });
      })
      .catch(() => { jobInProgress = false; });
  }

  // Se ejecuta dentro del editor, sin acceso al resto de este archivo. Sin
  // encargo devuelve la secuencia; con él, inserta o retira los trazos usando
  // las mismas identidades de diapositiva.
  function runEditorCommand(job, callback) {
    window.Asc.scope = window.Asc.scope || {};
    window.Asc.scope.mintInkJob = job;
    window.Asc.plugin.callCommand(function () {
      const presentation = Api.GetPresentation();
      const slides = presentation.GetAllSlides();
      function hashInEditor(value) {
        let hash = 2166136261;
        for (let k = 0; k < value.length; k += 1) {
          hash ^= value.charCodeAt(k);
          hash = Math.imul(hash, 16777619);
        }
        return (hash >>> 0).toString(16).padStart(8, "0");
      }
      // El ID interno de la diapositiva no cambia al editarla, pero la API no lo
      // expone y su propiedad está minificada: se localiza por su forma
      // («1456» o «1_23»), presente y única en todas las diapositivas.
      function findSlideIdKey() {
        const first = slides[0] && slides[0].Slide;
        if (!first) return null;
        for (const key of Object.keys(first)) {
          const seen = new Set();
          for (const slide of slides) {
            const value = slide.Slide && slide.Slide[key];
            if (typeof value !== "string" || !/^\d+(_\d+)?$/.test(value)) break;
            seen.add(value);
          }
          if (seen.size === slides.length) return key;
        }
        return null;
      }
      const slideIdKey = findSlideIdKey();
      const ids = [];
      const occurrences = Object.create(null);
      for (let i = 0; i < slides.length; i += 1) {
        const slide = slides[i];
        let identity = slideIdKey ? "slide-" + slide.Slide[slideIdKey] : "";
        if (!identity) try {
          if (typeof slide.GetInternalId === "function") {
            const value = slide.GetInternalId();
            if (value !== null && value !== undefined && String(value)) identity = "slide-" + String(value);
          }
        } catch (e) {}
        if (!identity) {
          try {
            const drawings = slide.GetAllDrawings();
            for (let j = 0; j < drawings.length; j += 1) {
              const drawing = drawings[j];
              if (drawing && typeof drawing.GetInternalId === "function") {
                const value = drawing.GetInternalId();
                if (value !== null && value !== undefined && String(value)) {
                  identity = "drawing-" + String(value);
                  break;
                }
              }
            }
          } catch (e) {}
        }
        if (!identity) {
          try { identity = "fingerprint-" + hashInEditor(JSON.stringify(slide.ToJSON())); }
          catch (e) { identity = "position-" + i; }
        }
        const occurrence = occurrences[identity] || 0;
        occurrences[identity] = occurrence + 1;
        if (occurrence > 0) identity += "-duplicate-" + occurrence;
        ids.push(identity);
      }
      const job = Asc.scope.mintInkJob;
      if (!job) {
        return {
          currentIndex: presentation.GetCurSlideIndex(), slideIds: ids,
          width: presentation.GetWidth(), height: presentation.GetHeight()
        };
      }
      const removeByName = (names) => {
        for (const slide of slides) {
          for (const drawing of slide.GetAllDrawings()) {
            if (names.includes(drawing.GetName())) drawing.Delete();
          }
        }
      };
      if (job.action === "remove") {
        removeByName(job.names);
        return { ok: true };
      }
      // Todo o nada: se comprueban todas las diapositivas antes de insertar.
      if (job.layers.some((layer) => !ids.includes(layer.slideId))) {
        return { ok: false, message: "Una diapositiva con trazos ya no existe en ONLYOFFICE." };
      }
      try {
        const width = presentation.GetWidth(), height = presentation.GetHeight();
        for (const layer of job.layers) {
          const image = Api.CreateImage(layer.png,
            Math.round(layer.width * width), Math.round(layer.height * height));
          image.SetName(layer.name);
          image.SetPosition(Math.round(layer.x * width), Math.round(layer.y * height));
          if (!slides[ids.indexOf(layer.slideId)].AddObject(image)) throw new Error("AddObject");
        }
        return { ok: true };
      } catch (e) {
        removeByName(job.layers.map((layer) => layer.name));
        return { ok: false, message: "ONLYOFFICE no pudo insertar los trazos (" + e + ")." };
      }
    }, false, Boolean(job), callback);
    window.Asc.scope.mintInkJob = null;
  }

  function collectSlideState(requestedIndex) {
    if (requestInProgress) { pendingIndex = requestedIndex; return; }
    requestInProgress = true;
    showStatus("Consultando la secuencia de diapositivas en ONLYOFFICE…");
    if (typeof window.Asc.plugin.callCommand !== "function") {
      requestInProgress = false;
      showStatus("La API callCommand de ONLYOFFICE no está disponible.");
      return;
    }
    runEditorCommand(null, function (state) {
      requestInProgress = false;
      if (!state || !Array.isArray(state.slideIds) || state.slideIds.length === 0) {
        showStatus("ONLYOFFICE no devolvió una secuencia válida de diapositivas.");
        return;
      }
      // El evento onChangeCurrentSlide ya entrega el índice exacto (base cero).
      // Usarlo evita que una consulta asíncrona devuelva un índice anterior.
      // Solo el bootstrap inicial consulta GetCurSlideIndex().
      const index = Number.isInteger(requestedIndex) && requestedIndex >= 0
        ? requestedIndex : state.currentIndex;
      if (!Number.isInteger(index) || index < 0 || index >= state.slideIds.length) {
        showStatus("ONLYOFFICE devolvió un índice fuera de la secuencia.");
        return;
      }
      eventCount += 1;
      slideElement.textContent = "Diapositiva " + (index + 1);
      if (state.width > 0 && state.height > 0) slideAspect = state.width / state.height;
      lastState = { index: index, slideIds: state.slideIds };
      const url = stateUrl(lastState);
      console.info("[Mint Ink] Secuencia ONLYOFFICE:", {
        slideIndex: index, slideCount: state.slideIds.length,
        slideIds: state.slideIds, eventCount, eventMode
      });
      console.info("[Mint Ink] Enviando secuencia e índice al puente local:", url);
      showStatus("Enviando diapositiva " + (index + 1) + " y " +
        state.slideIds.length + " identidades a Mint Ink…");
      const controller = new AbortController();
      const timeoutId = setTimeout(() => controller.abort(), 5000);
      fetch(url, { method: "GET", mode: "cors", cache: "no-store", signal: controller.signal })
        .then((response) => {
          clearTimeout(timeoutId);
          if (!response.ok) throw new Error("HTTP " + response.status);
          checkForJob(response);
          console.info("[Mint Ink] Secuencia de diapositivas entregada; HTTP", response.status);
          showStatus("Sincronización enviada: " + state.slideIds.length +
            " diapositivas. Activa: " + (index + 1) + ". HTTP " + response.status + ".");
        })
        .catch((error) => {
          clearTimeout(timeoutId);
          const reason = error.name === "AbortError" ? "tiempo de espera agotado" : error.message;
          console.error("[Mint Ink] Falló el envío de la secuencia:", reason, error);
          showStatus("No se pudo sincronizar la secuencia con Mint Ink: " + reason);
        });
      if (pendingIndex !== null) {
        const nextIndex = pendingIndex; pendingIndex = null; collectSlideState(nextIndex);
      }
    });
  }
  // Mint Ink puede abrirse después que el documento o reiniciarse. Repetir el
  // último estado (hb=1) le permite recuperarlo; si ya está al día, lo ignora.
  // También informa si la diapositiva se movió (zoom, paneles, ventana) y
  // recoge los encargos de guardado.
  function sendHeartbeat() {
    if (!lastState || requestInProgress || jobInProgress) return;
    // Otra pestaña está delante. En la proyección el editor también queda
    // oculto, pero sigue siendo el documento activo.
    if (document.hidden && !inSlideShow) return;
    if (Date.now() - lastSent < 950 && readSlideRect() === lastRect) return;
    fetch(stateUrl(lastState) + "&hb=1", { method: "GET", mode: "cors", cache: "no-store" })
      .then(checkForJob).catch(() => {});
  }
  // La proyección tiene sus propios eventos; el índice del editor no se mueve.
  function onSlideShowSlideChanged(data) {
    const index = data && data.slideIndex;
    if (!Number.isInteger(index) || index < 0) return;
    inSlideShow = true;
    collectSlideState(index);
  }
  function onSlideShowEnd() {
    inSlideShow = false;
    collectSlideState(null);
  }
  function onCurrentSlideChanged(index) {
    if (inSlideShow) return;
    if (typeof index !== "number" || !Number.isInteger(index) || index < 0) {
      showStatus("ONLYOFFICE envió un índice no válido: " + String(index)); return;
    }
    collectSlideState(index);
  }
  window.Asc = window.Asc || {};
  window.Asc.plugin = window.Asc.plugin || {};
  window.Asc.plugin.init = function () {
    showStatus("Plugin iniciado. Registrando evento y leyendo la secuencia…");
    if (typeof this.attachEditorEvent === "function") {
      eventMode = "attachEditorEvent";
      this.attachEditorEvent("onChangeCurrentSlide", onCurrentSlideChanged);
    } else if (typeof this.attachEvent === "function") {
      eventMode = "attachEvent (API anterior)";
      this.attachEvent("onChangeCurrentSlide", onCurrentSlideChanged);
    } else {
      eventMode = "event_onChangeCurrentSlide";
      this.event_onChangeCurrentSlide = onCurrentSlideChanged;
    }
    if (typeof this.attachEditorEvent === "function") {
      this.attachEditorEvent("onSlideShowSlideChanged", onSlideShowSlideChanged);
      this.attachEditorEvent("onSlideShowEnd", onSlideShowEnd);
    }
    collectSlideState(null);
    setInterval(sendHeartbeat, 250);
  };
  window.Asc.plugin.button = function () {};
  window.Asc.plugin.onDestroy = function () {
    if (typeof this.detachEditorEvent === "function" && eventMode === "attachEditorEvent") {
      this.detachEditorEvent("onChangeCurrentSlide");
      this.detachEditorEvent("onSlideShowSlideChanged");
      this.detachEditorEvent("onSlideShowEnd");
    }
  };
})();
