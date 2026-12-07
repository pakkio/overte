import overte

# The total is kept in the object's User Data field, so everyone sees the same number and it is
# still there after a restart. Anything else written in that field is replaced.
@overte.on_touch
def touched(entity, who):
    stored = entity.get("userData")
    total = int(stored) + 1 if stored and stored.isdigit() else 1
    entity.set(userData=str(total))
    entity.say(who + " touched me! (total touches: " + str(total) + ")")
