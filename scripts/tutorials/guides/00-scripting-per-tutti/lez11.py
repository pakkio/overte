import corso

scritta = corso.cartello("Tre...", 0, 0)

def via():
    scritta.scrivi("Via!")
    corso.cubo(0, 0.6, "verde")

corso.dopo(1, lambda: scritta.scrivi("Due..."))
corso.dopo(2, lambda: scritta.scrivi("Uno..."))
corso.dopo(3, via)
