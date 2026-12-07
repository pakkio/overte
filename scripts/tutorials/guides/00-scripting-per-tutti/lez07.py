import corso

def torre(x, colore):
    for piano in range(3):
        corso.cubo(x, piano * 0.3, colore)

torre(-0.8, "rosso")
torre(0, "giallo")
torre(0.8, "verde")
