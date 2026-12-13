import overte

@overte.on_touch
def touched(entity, who):
    entity.say(who + " touched me! (touch #" + str(overte.count()) + ")")
