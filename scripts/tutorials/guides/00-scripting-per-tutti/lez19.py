import corso

campana = corso.cubo(0, 0, "giallo")
colpi = 0

def suona(oggetto):
    global colpi
    colpi = colpi + 1
    corso.di("Din don! Colpo numero " + str(colpi))

corso.al_clic(campana, suona)
