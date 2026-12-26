(() => {
  "use strict";
  const slideElement = document.getElementById("slide");
  const detailElement = document.getElementById("detail");
  let eventCount = 0;
  let eventMode = "not-registered";
  let requestInProgress = false;
  let pendingIndex = null;
  let inSlideShow = false;
  let lastUrl = null;
  function showStatus(message) { detailElement.textContent = message; }
  function collectSlideState(requestedIndex) {
    if (requestInProgress) { pendingIndex = requestedIndex; return; }
    requestInProgress = true;
    showStatus("Consultando la secuencia de diapositivas en ONLYOFFICE…");
    if (typeof window.Asc.plugin.callCommand !== "function") {
      requestInProgress = false;
      showStatus("La API callCommand de ONLYOFFICE no está disponible.");
      return;
    }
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
      return { currentIndex: presentation.GetCurSlideIndex(), slideIds: ids };
    }, false, false, function (state) {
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
      const url = "http://127.0.0.1:17643/slide?index=" + index +
        "&ids=" + state.slideIds.map((id) => encodeURIComponent(id)).join(",") +
        "&token=mint-ink-onlyoffice-slide-sync-v1" +
        (inSlideShow ? "&show=1" : "");
      lastUrl = url;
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
  function sendHeartbeat() {
    if (!lastUrl || requestInProgress || document.hidden) return;
    fetch(lastUrl + "&hb=1", { method: "GET", mode: "cors", cache: "no-store" }).catch(() => {});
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
    setInterval(sendHeartbeat, 1000);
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
