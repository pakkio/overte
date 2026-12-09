//
//  diskPlayer.js
//
//  A disk player: click (or trigger) it to start the music, click again to stop it.
//  Everybody in the domain hears it, because the sound is played through an audio injector
//  and the audio mixer sends it to every avatar near the player (like a speaker in the world).
//
//  Optional settings, as JSON in the entity's userData:
//      soundURL : URL of a .wav or .mp3 file (default: Beethoven, Moonlight Sonata, public domain).
//      volume   : 0.0 - 1.0 (default 0.6).
//      loop     : true / false (default true).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

(function () {
    var DEFAULT_URL = "https://upload.wikimedia.org/wikipedia/commons/8/86/" +
        "Beethoven_-_Moonlight_Sonata_Op-27_No-2_%28Piano_Performance_by_eld%C3%BCendes%C3%BCarez%29.wav";
    var DEFAULT_VOLUME = 0.6;
    var CHANNEL = "overte.diskPlayer";

    var _this;
    var entityID;
    var sound = null;
    var soundURL = "";
    var injector = null;   // only exists on the client that pressed play
    var remotePlaying = false;  // another client is playing it

    function send(action) {
        Messages.sendMessage(CHANNEL, JSON.stringify({ id: entityID, action: action }));
    }

    function readSettings() {
        var settings = { soundURL: DEFAULT_URL, volume: DEFAULT_VOLUME, loop: true };
        try {
            var data = JSON.parse(Entities.getEntityProperties(entityID, ["userData"]).userData || "{}");
            if (typeof data.soundURL === "string" && data.soundURL) { settings.soundURL = data.soundURL; }
            if (typeof data.volume === "number") { settings.volume = Math.max(0, Math.min(1, data.volume)); }
            if (typeof data.loop === "boolean") { settings.loop = data.loop; }
        } catch (e) {
            // invalid userData: use the defaults
        }
        return settings;
    }

    function isPlaying() {
        return injector !== null && injector.isPlaying();
    }

    function stopLocal() {
        if (injector !== null) {
            injector.stop();
            injector = null;
            send("stopped");
        }
    }

    function start() {
        var settings = readSettings();
        if (sound === null || soundURL !== settings.soundURL) {
            soundURL = settings.soundURL;
            sound = SoundCache.getSound(soundURL);
        }
        if (!sound.downloaded) {
            // not loaded yet: try again as soon as it is
            sound.ready.connect(function () { if (!isPlaying()) { start(); } });
            return;
        }
        var position = Entities.getEntityProperties(entityID, ["position"]).position;
        injector = Audio.playSound(sound, {
            position: position,
            volume: settings.volume,
            loop: settings.loop,
            localOnly: false
        });
        send("playing");
    }

    function toggle() {
        if (isPlaying()) {
            stopLocal();
        } else if (remotePlaying) {
            send("stop");   // the client that started it will stop it
        } else {
            start();
        }
    }

    function onMessage(channel, message, sender) {
        if (channel !== CHANNEL) { return; }
        try {
            var data = JSON.parse(message);
            if (data.id !== entityID) { return; }
            if (data.action === "stop") { stopLocal(); }
            else if (data.action === "playing" && !isPlaying()) { remotePlaying = true; }
            else if (data.action === "stopped") { remotePlaying = false; }
        } catch (e) {
            // ignore
        }
    }

    this.preload = function (id) {
        _this = this;
        entityID = id;
        Messages.subscribe(CHANNEL);
        Messages.messageReceived.connect(onMessage);
        sound = SoundCache.getSound(readSettings().soundURL);
        soundURL = readSettings().soundURL;
    };

    this.clickDownOnEntity = function () {
        print("diskPlayer: click, sound downloaded: " + (sound !== null && sound.downloaded));
        toggle();
    };
    this.startFarTrigger = function () { toggle(); };
    this.startNearTrigger = function () { toggle(); };

    this.unload = function () {
        stopLocal();
        Messages.messageReceived.disconnect(onMessage);
        Messages.unsubscribe(CHANNEL);
    };
})
