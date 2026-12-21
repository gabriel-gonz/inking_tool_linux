# Mint Ink Slide Sync — ONLYOFFICE plugin prototype

This is the first integration milestone: verify that ONLYOFFICE Desktop Editors
reports slide changes through its native plugin API. The plugin is displayed in
the right-side panel (not a modal window), so the slide thumbnails remain clickable. It does not yet send events
to the Mint Ink C++ process and does not modify annotation or PPTX save logic.

## What it tests

- Registers the `onChangeCurrentSlide` presentation editor event.
- Displays the current slide number whenever ONLYOFFICE reports a change.
- Logs the zero-based slide index to the plugin console.

The plugin API documents `onChangeCurrentSlide` as the event called when the
current slide changes. Its argument is the new slide index. The code uses
`attachEditorEvent` on API versions that support it and falls back to the older
event registration methods on earlier versions.

## Install on Linux Mint

1. From the repository root, enter `integrations/onlyoffice-plugin`.
2. Create a `.plugin` archive whose contents are the files in this directory
   (do not include the parent directory itself):

   ```bash
   cd integrations/onlyoffice-plugin
   zip -r ../mint-ink-slide-sync.plugin config.json index.html index.js
   ```

3. In ONLYOFFICE Presentation, open **Plugins → Plugin Manager**.
4. Choose **Install plugin manually** and select
   `integrations/mint-ink-slide-sync.plugin`.
5. Open **Plugins → Mint Ink Slide Sync**. It should appear in the right-side panel,
not as a blocking dialog.
6. Select different slides in the slide thumbnail pane. The plugin window should
   update with the active slide number.

If the plugin window remains open, it should continue receiving slide-change
events. Close it after the test.

## Expected result

Selecting slide 2 should display `Diapositiva 2`; selecting slide 1 should
display `Diapositiva 1`. The console should show the zero-based index and
incrementing event count.

## Current limitations

- This milestone is only an event-detection test.
- No localhost bridge is implemented yet.
- No file-system access, document mutation, annotation storage, or PPTX export
  is performed by the plugin.
- The native visual matcher remains unchanged until the plugin event path is
  proven on the user's installed ONLYOFFICE version.
