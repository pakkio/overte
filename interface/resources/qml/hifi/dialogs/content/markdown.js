//
//  markdown.js
//
//  Turns the Markdown of the guide lessons into the rich text that QML can show, with coloured
//  titles, code boxes, highlighted notes and buttons. It covers what the lessons use, not all of
//  Markdown. All text from the file is escaped, so a document cannot add its own HTML.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

.pragma library

var SECTIONS = { "JavaScript": ["#f7df1e", "#1c1c1c"], "Lua": ["#2748a8", "#ffffff"], "Python": ["#2e7d4f", "#ffffff"] };
// Notes that start with one of these bold words get their own colour: background, label colour.
var NOTES = {
    "Obiettivo": ["#e3f0ff", "#0b5cad"], "Suggerimento": ["#e0f6f4", "#00695c"],
    "Attenzione": ["#fff1dc", "#a85600"], "Errore comune": ["#fff1dc", "#a85600"],
    "Sfida": ["#f1e8ff", "#6a2fb0"], "Esercizio": ["#f1e8ff", "#6a2fb0"], "Soluzione": ["#e6f6e6", "#1e7a2f"]
};
var KEYWORDS = {
    javascript: "var let const function return if else for while new class constructor this true false null",
    lua: "local function end return if then else elseif for in do while true false nil and or not",
    python: "def return if else elif for in while class import global lambda True False None and or not"
};
var COMMENTS = { javascript: "\\/\\/.*", lua: "--.*", python: "#.*" };

function escape(text) {
    return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
}

function colour(color, text) {
    return "<span style=\"color:" + color + "\">" + text + "</span>";
}

function highlight(line, language) {
    if (!KEYWORDS[language]) {
        return escape(line);
    }
    var words = KEYWORDS[language].split(" ");
    var token = new RegExp("(" + COMMENTS[language] + ")|(\"[^\"]*\"|'[^']*')|(\\b\\d+(?:\\.\\d+)?\\b)|([A-Za-z_]\\w*)", "g");
    var result = "";
    var done = 0;
    var match;
    while ((match = token.exec(line)) !== null) {
        var text = escape(match[0]);
        if (match[1]) {
            text = colour("#8a93a8", text);
        } else if (match[2]) {
            text = colour("#a6e3a1", text);
        } else if (match[3]) {
            text = colour("#fab387", text);
        } else if (words.indexOf(match[4]) !== -1) {
            text = colour("#cba6f7", text);
        }
        result += escape(line.slice(done, match.index)) + text;
        done = token.lastIndex;
    }
    return result + escape(line.slice(done));
}

function codeBox(lines, language) {
    return "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"10\" bgcolor=\"#1e1e2e\"><tr><td>" +
        "<pre style=\"color:#e6e9f4; font-family:Consolas,monospace; font-size:14px\">" +
        lines.map(function (line) { return highlight(line, language); }).join("\n") +
        "</pre></td></tr></table>";
}

function inline(text) {
    var codes = [];
    text = text.replace(/`([^`]+)`/g, function (all, code) {
        codes.push(code);
        return "\u0001" + (codes.length - 1) + "\u0001";
    });
    text = escape(text);
    text = text.replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>");
    text = text.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, "<a href=\"$2\">$1</a>");
    return text.replace(/\u0001(\d+)\u0001/g, function (all, index) {
        return "<span style=\"font-family:Consolas,monospace; background-color:#e9ecf5; color:#3b2f7f\">&nbsp;" +
            escape(codes[Number(index)]) + "&nbsp;</span>";
    });
}

// A line made only of "run:" and "stop:" links becomes a row of buttons.
function buttons(line) {
    var link = /\[([^\]]+)\]\(((?:run|stop):[^)\s]*)\)/g;
    if (line.replace(link, "").trim() !== "") {
        return null;
    }
    var cells = "";
    var match;
    while ((match = link.exec(line)) !== null) {
        var name = match[1].replace(/^[^A-Za-z]+/, "");
        var style = match[2].indexOf("stop:") === 0 ? ["#c0392b", "#ffffff"] : (SECTIONS[name] || ["#3b2f7f", "#ffffff"]);
        cells += "<td bgcolor=\"" + style[0] + "\"><a href=\"" + escape(match[2]) + "\" style=\"text-decoration:none\">" +
            "<span style=\"color:" + style[1] + "; font-size:18px; font-weight:bold; text-decoration:none\">" +
            "&nbsp;&nbsp;" + escape(match[1]) + "&nbsp;&nbsp;</span></a></td>";
    }
    return cells === "" ? null : "<table cellspacing=\"6\" cellpadding=\"9\"><tr>" + cells + "</tr></table>";
}

function note(text) {
    var label = /^\*\*([^*]+?)\.?\*\*/.exec(text);
    var style = (label && NOTES[label[1]]) || ["#eef0f5", "#3b2f7f"];
    var body = text;
    var title = "";
    if (label) {
        title = "<span style=\"color:" + style[1] + "; font-weight:bold\">" + escape(label[1].toUpperCase()) + "</span><br/>";
        body = text.slice(label[0].length).trim();
    }
    return "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"10\" bgcolor=\"" + style[0] + "\" style=\"margin-top:10px\">" +
        "<tr><td>" + title + inline(body) + "</td></tr></table>";
}

function heading(level, text) {
    if (level === 1) {
        return "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"14\" bgcolor=\"#3b2f7f\"><tr><td>" +
            "<span style=\"color:#ffffff; font-size:24px; font-weight:bold\">" + inline(text) + "</span></td></tr></table>";
    }
    if (level === 2) {
        var style = SECTIONS[text] || ["#e9e5fb", "#3b2f7f"];
        return "<table cellspacing=\"0\" cellpadding=\"7\" style=\"margin-top:18px\"><tr><td bgcolor=\"" + style[0] + "\">" +
            "<span style=\"color:" + style[1] + "; font-size:19px; font-weight:bold\">&nbsp;" + inline(text) +
            "&nbsp;</span></td></tr></table>";
    }
    return "<p style=\"margin-top:14px; color:#3b2f7f; font-size:20px; font-weight:bold\">" + inline(text) + "</p>";
}

function toHtml(markdown) {
    var lines = String(markdown).replace(/\r/g, "").split("\n");
    var html = "";
    var paragraph = [];
    var list = "";

    function closeParagraph() {
        if (paragraph.length) {
            var text = paragraph.join(" ");
            var label = /^\*\*([^*]+?)\.?\*\*/.exec(text);
            html += label && NOTES[label[1]] ? note(text) :
                "<p style=\"margin-top:10px; margin-bottom:0px\">" + inline(text) + "</p>";
            paragraph = [];
        }
    }
    function closeList() {
        if (list) {
            html += "</" + list + ">";
            list = "";
        }
    }
    function close() {
        closeParagraph();
        closeList();
    }

    for (var i = 0; i < lines.length; i++) {
        var line = lines[i];
        var match;
        if ((match = /^```\s*(\w*)/.exec(line))) {
            close();
            var fenced = [];
            for (i++; i < lines.length && !/^```/.test(lines[i]); i++) {
                fenced.push(lines[i]);
            }
            html += codeBox(fenced, match[1]);
        } else if (/^ {4}/.test(line) && !paragraph.length && !list) {
            var indented = [];
            for (; i < lines.length && (/^ {4}/.test(lines[i]) || (lines[i] === "" && /^ {4}/.test(lines[i + 1] || ""))); i++) {
                indented.push(lines[i].slice(4));
            }
            i--;
            html += codeBox(indented, "");
        } else if (line.trim() === "") {
            close();
        } else if ((match = /^(#{1,6})\s+(.*)$/.exec(line))) {
            close();
            html += heading(match[1].length, match[2]);
        } else if ((match = /^>\s?(.*)$/.exec(line))) {
            close();
            html += note(match[1]);
        } else if ((match = /^\s*(?:([-*])|\d+\.)\s+(.*)$/.exec(line))) {
            closeParagraph();
            var kind = match[1] ? "ul" : "ol";
            if (list !== kind) {
                closeList();
                html += "<" + kind + ">";
                list = kind;
            }
            html += "<li style=\"margin-top:5px\">" + inline(match[2]) + "</li>";
        } else if (buttons(line)) {
            close();
            html += buttons(line);
        } else {
            closeList();
            paragraph.push(line.trim());
        }
    }
    close();
    return html;
}
