// cr-rma.js — header-level "Delete all" button.

"use strict";

function deleteAll() {
  post("/ctl/rma", {});
  panels_close_all();
}

headerButton("rma-btn", "Delete all", "every item of the net", () => {
  itemDialog(`Delete every item of ${g_net || "the net"}? Undo makes them again, ` +
             "not what was typed in the machines.")
    .buttons([["Cancel", "", () => {}],
              ["Delete all", "bad", () => teachUndo("del all", [], deleteAll)]]);
}, "bad");
