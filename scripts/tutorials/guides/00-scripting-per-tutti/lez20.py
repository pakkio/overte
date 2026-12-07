import corso
import random

punti = 0
secondi = 20
cubo = corso.cubo(0, 0, "rosso")
scritta = corso.cartello("Acchiappami!", 0, 1.2)

def preso(oggetto):
    global punti
    if secondi > 0:
        punti = punti + 1
        cubo.sposta(random.random() * 2 - 1, random.random() * 0.8 - 0.2)

def orologio():
    global secondi
    if secondi > 0:
        secondi = secondi - 1
        scritta.scrivi("Tempo " + str(secondi) + "   Punti " + str(punti))
    else:
        scritta.scrivi("Fine! Punti: " + str(punti))

corso.al_clic(cubo, preso)
corso.ogni(1, orologio)
