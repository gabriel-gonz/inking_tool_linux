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
