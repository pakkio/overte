import corso

class Contatore:
    def __init__(self, x, colore):
        self.clic = 0
        self.scritta = corso.cartello("0", x, 0.5)
        corso.al_clic(corso.cubo(x, 0, colore), self.conta)

    def conta(self, oggetto):
        self.clic = self.clic + 1
        self.scritta.scrivi(self.clic)

Contatore(-1.2, "blu")
Contatore(1.2, "rosso")
