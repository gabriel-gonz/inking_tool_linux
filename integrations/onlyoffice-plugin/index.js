(() => {
  "use strict";

  const slideElement = document.getElementById("slide");
  const detailElement = document.getElementById("detail");
  let eventCount = 0;

  function showStatus(message) {
    detailElement.textContent = message;
  }

  window.Asc = window.Asc || {};
  window.Asc.plugin = window.Asc.plugin || {};

  window.Asc.plugin.init = function () {
    showStatus("Plugin iniciado. Esperando onChangeCurrentSlide…");

    if (typeof window.Asc.plugin.attachEditorEvent !== "function") {
      slideElement.textContent = "API no disponible";
      showStatus("ONLYOFFICE no expuso attachEditorEvent en esta versión.");
      return;
    }

    window.Asc.plugin.attachEditorEvent("onChangeCurrentSlide", (index) => {
      if (!Number.isInteger(index) || index < 0) {
        showStatus("Se recibió un índice de diapositiva no válido.");
        return;
      }

      eventCount += 1;
      slideElement.textContent = "Diapositiva " + (index + 1);
      showStatus(
        "Evento nativo recibido: índice " + index +
        " (base cero). Eventos recibidos: " + eventCount
      );

      console.info("[Mint Ink] ONLYOFFICE current slide changed:", {
        slideIndex: index,
        slideNumber: index + 1,
        eventCount
      });
    });
  };

  window.Asc.plugin.button = function () {
    this.executeCommand("close", "");
  };
})();
