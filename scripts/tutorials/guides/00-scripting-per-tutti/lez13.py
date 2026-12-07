import corso

cubo = corso.cubo(0, 0, "arancione")
x = 0
direzione = 1

def passo():
    global x, direzione
    x = x + 0.03 * direzione
    if x > 1 or x < -1:
        direzione = -direzione
    cubo.sposta(x, 0)

corso.ogni(0.05, passo)
