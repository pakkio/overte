import corso

cubo = corso.cubo(0, 0, "giallo")
acceso = True

def lampeggia():
    global acceso
    acceso = not acceso
    cubo.colora("giallo" if acceso else "nero")

corso.ogni(0.5, lampeggia)
