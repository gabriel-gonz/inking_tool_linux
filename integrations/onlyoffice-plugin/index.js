(() => {
  "use strict";

  const slideElement = document.getElementById("slide");
  const detailElement = document.getElementById("detail");
  let eventCount = 0;
  let eventMode = "not-registered";

  function showStatus(message) {
    detailElement.textContent = message;
  }

  function onCurrentSlideChanged(index) {
    if (typeof index !== "number" || !Number.isInteger(index) || index < 0) {
      showStatus("ONLYOFFICE envió un índice no válido: " + String(index));
      return;
    }

    eventCount += 1;
    slideElement.textContent = "Diapositiva " + (index + 1);
    showStatus(
      "Evento nativo recibido: índice " + index +
      " (base cero). Eventos recibidos: " + eventCount +
      ". Registro: " + eventMode
    );

    console.info("[Mint Ink] ONLYOFFICE current slide changed:", {
      slideIndex: index,
      slideNumber: index + 1,
      eventCount,
      eventMode
    });

    // Notify the native Mint Ink process. The loopback bridge is optional:
    // the plugin remains useful for diagnostics when Mint Ink is not running.
    const url = "http://127.0.0.1:17643/slide?index=" + index +
      "&token=mint-ink-onlyoffice-slide-sync-v1";
    showStatus(
      "Evento nativo recibido: índice " + index +
      ". Enviando a Mint Ink Toolbar…"
    );
    fetch(url, { method: "GET", mode: "cors", cache: "no-store" })
      .then((response) => {
        if (!response.ok) throw new Error("HTTP " + response.status);
        console.info("[Mint Ink] Slide event delivered to desktop toolbar.");
        showStatus(
          "Evento enviado correctamente a Mint Ink. Diapositiva " +
          (index + 1) + ". HTTP " + response.status + "."
        );
      })
      .catch((error) => {
        console.warn("[Mint Ink] Desktop bridge unavailable:", error.message);
        showStatus(
          "Evento nativo recibido (diapositiva " + (index + 1) +
          "), pero falló el envío a Mint Ink: " + error.message +
          ". Revisa CORS/acceso a la red local."
        );
      });
  }

  window.Asc = window.Asc || {};
  window.Asc.plugin = window.Asc.plugin || {};

  window.Asc.plugin.init = function () {
    showStatus("Plugin iniciado. Registrando evento de cambio de diapositiva…");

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

    showStatus("Escuchando cambios mediante " + eventMode + ". Selecciona otra diapositiva.");
  };

  window.Asc.plugin.button = function () {};

  window.Asc.plugin.onDestroy = function () {
    if (typeof this.detachEditorEvent === "function" &&
        eventMode === "attachEditorEvent") {
      this.detachEditorEvent("onChangeCurrentSlide");
    }
  };
})();
