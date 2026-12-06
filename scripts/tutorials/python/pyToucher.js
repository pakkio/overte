//
//  pyToucher.js
//
//  Entity script: put this file's URL in an entity's "script" property.
//  When someone touches the entity, toucher.py posts a line in local chat.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

(function () {
    return Script.require("../../modules/python.js").entityUrl(Script.resolvePath("toucher.py"));
});
