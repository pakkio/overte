import corso

cubo = corso.cubo(0, 0, "rosso")
scritta = corso.cartello("", 0, 0.6)

def misura():
    metri = corso.distanza(cubo)
    scritta.scrivi("Distanza: " + str(round(metri, 1)) + " m")
    cubo.colora("verde" if metri < 1.5 else "rosso")

corso.ogni(0.3, misura)
