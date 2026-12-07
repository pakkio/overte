import corso

for i in range(6):
    colore = "bianco"
    if i % 2 == 0:
        colore = "nero"
    corso.cubo(-1.25 + i * 0.5, 0, colore)
