import corso

cubo = corso.cubo(0, 0, "rosso")

def cliccato(oggetto):
    cubo.colora("verde")

corso.al_clic(cubo, cliccato)
