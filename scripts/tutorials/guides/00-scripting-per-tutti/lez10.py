import corso

clic = 0
cubo = corso.cubo(0, 0, "blu")
scritta = corso.cartello("Cliccami!", 0, 0.6)

def cliccato(oggetto):
    global clic
    clic = clic + 1
    scritta.scrivi("Clic: " + str(clic))

corso.al_clic(cubo, cliccato)
