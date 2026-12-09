//
//  createDiskPlayer.js
//
//  Run this script to rez a disk player in front of you. Click it to play classical music
//  (Beethoven, Moonlight Sonata); click again to stop. See entity_scripts/diskPlayer.js
//  for the userData settings (soundURL, volume, loop).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

(function () {
    var SCRIPT_URL = Script.resolvePath("entity_scripts/diskPlayer.js");
    var position = Vec3.sum(Vec3.sum(MyAvatar.position, { x: 0, y: 0.3, z: 0 }),
        Vec3.multiply(1.5, Quat.getForward(Camera.getOrientation())));

    // a flat black disk, like a record player
    Entities.addEntity({
        type: "Shape",
        shape: "Cylinder",
        name: "Disk player",
        position: position,
        dimensions: { x: 0.5, y: 0.08, z: 0.5 },
        color: { red: 30, green: 30, blue: 30 },
        script: SCRIPT_URL,
        userData: JSON.stringify({ volume: 0.6, loop: true, grab: { triggerable: true } }),
        lifetime: 3600
    });
    Script.stop();
})();
