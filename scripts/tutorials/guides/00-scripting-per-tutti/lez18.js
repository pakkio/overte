Script.include(Script.resolvePath("corso.js"));

class Contatore {
    constructor(x, colore) {
        this.clic = 0;
        this.scritta = corso.cartello("0", x, 0.5);
        corso.al_clic(corso.cubo(x, 0, colore), () => this.conta());
    }

    conta() {
        this.clic = this.clic + 1;
        this.scritta.scrivi(this.clic);
    }
}

new Contatore(-1.2, "blu");
new Contatore(1.2, "rosso");
