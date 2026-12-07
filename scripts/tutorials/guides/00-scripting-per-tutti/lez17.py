import corso

frutti = {"rosso": "fragola", "giallo": "banana", "verde": "mela"}
scritta = corso.cartello("Clicca un cubo", 0, 0.6)

def crea(colore, x):
    cubo = corso.cubo(x, 0, colore)
    corso.al_clic(cubo, lambda oggetto: scritta.scrivi("Questa è una " + frutti[colore]))

x = -0.7
for colore in frutti:
    crea(colore, x)
    x = x + 0.7
