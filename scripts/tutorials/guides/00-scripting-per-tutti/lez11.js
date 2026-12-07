Script.include(Script.resolvePath("corso.js"));

var scritta = corso.cartello("Tre...", 0, 0);
corso.dopo(1, function () { scritta.scrivi("Due..."); });
corso.dopo(2, function () { scritta.scrivi("Uno..."); });
corso.dopo(3, function () {
    scritta.scrivi("Via!");
    corso.cubo(0, 0.6, "verde");
});
