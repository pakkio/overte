import corso

cubo = corso.cubo(0, 0, "viola")
angolo = 0

def gira():
    global angolo
    angolo = (angolo + 5) % 360
    cubo.ruota(angolo)

corso.ogni(0.05, gira)
