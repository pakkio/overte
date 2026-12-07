import corso
import random

colori = ["rosso", "verde", "blu", "giallo", "viola"]
cubo = corso.cubo(0, 0, "bianco")

def cliccato(oggetto):
    cubo.colora(random.choice(colori))

corso.al_clic(cubo, cliccato)
