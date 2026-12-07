#!/usr/bin/env python3
#
#  mini_metaverse.py
#  tools/mini-metaverse
#
#  Created by Overte e.V. on 2026-12-05.
#  Copyright 2026 Overte e.V.
#
#  A small, self-contained login ("metaverse") server for Overte.
#  It implements the subset of the metaverse API that Interface and the domain-server
#  use for accounts: sign-up, OAuth password/refresh grants, profile, heartbeat/location,
#  public keys and account settings ("locker"), plus a web interface for users and admins.
#
#  Python 3.8+ standard library only. Data is kept in a SQLite file.
#
#  Distributed under the Apache License, Version 2.0.
#  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
#

import argparse
import base64
import email.parser
import email.policy
import getpass
import hashlib
import hmac
import html
import json
import re
import secrets
import sqlite3
import sys
import threading
import time
import uuid
from http.cookies import SimpleCookie
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, quote_plus, urlsplit

ACCESS_TOKEN_LIFETIME = 30 * 24 * 3600   # seconds
REFRESH_TOKEN_LIFETIME = 365 * 24 * 3600
WEB_SESSION_LIFETIME = 12 * 3600
ONLINE_WINDOW = 120                      # seconds since last heartbeat to be considered online
PBKDF2_ITERATIONS = 200_000
USERNAME_RE = re.compile(r"^[A-Za-z0-9_.]{2,30}$")  # what the domain-server accepts in key lookups
MAX_BODY = 1024 * 1024

SCHEMA = """
CREATE TABLE IF NOT EXISTS users (
    id INTEGER PRIMARY KEY,
    username TEXT NOT NULL UNIQUE COLLATE NOCASE,
    email TEXT NOT NULL DEFAULT '',
    pw_hash TEXT NOT NULL,
    is_admin INTEGER NOT NULL DEFAULT 0,
    disabled INTEGER NOT NULL DEFAULT 0,
    created REAL NOT NULL,
    last_seen REAL NOT NULL DEFAULT 0,
    session_id TEXT NOT NULL DEFAULT '',
    location TEXT NOT NULL DEFAULT '{}',
    public_key TEXT NOT NULL DEFAULT '',
    locker TEXT NOT NULL DEFAULT '{}'
);
CREATE TABLE IF NOT EXISTS tokens (
    token_hash TEXT PRIMARY KEY,
    user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    kind TEXT NOT NULL,            -- 'access', 'refresh' or 'web'
    expires REAL NOT NULL,
    csrf TEXT NOT NULL DEFAULT ''
);
CREATE TABLE IF NOT EXISTS settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
"""


# ---------------------------------------------------------------------------------------------------------------------
# Storage
# ---------------------------------------------------------------------------------------------------------------------

def hash_password(password):
    salt = secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode(), salt, PBKDF2_ITERATIONS)
    return "pbkdf2_sha256$%d$%s$%s" % (PBKDF2_ITERATIONS, salt.hex(), digest.hex())


def check_password(password, stored):
    try:
        algorithm, iterations, salt, digest = stored.split("$")
        if algorithm != "pbkdf2_sha256":
            return False
        candidate = hashlib.pbkdf2_hmac("sha256", password.encode(), bytes.fromhex(salt), int(iterations))
        return hmac.compare_digest(candidate.hex(), digest)
    except ValueError:
        return False


def hash_token(token):
    return hashlib.sha256(token.encode()).hexdigest()


class Store:
    def __init__(self, path):
        self.lock = threading.RLock()
        self.db = sqlite3.connect(path, check_same_thread=False)
        self.db.row_factory = sqlite3.Row
        self.db.execute("PRAGMA foreign_keys = ON")
        self.db.executescript(SCHEMA)
        self.db.commit()

    def query(self, sql, args=()):
        with self.lock:
            return self.db.execute(sql, args).fetchall()

    def one(self, sql, args=()):
        rows = self.query(sql, args)
        return rows[0] if rows else None

    def execute(self, sql, args=()):
        with self.lock:
            cursor = self.db.execute(sql, args)
            self.db.commit()
            return cursor

    # Settings.
    def get_setting(self, key, default):
        row = self.one("SELECT value FROM settings WHERE key = ?", (key,))
        return row["value"] if row else default

    def set_setting(self, key, value):
        self.execute("INSERT INTO settings(key, value) VALUES(?, ?) "
                     "ON CONFLICT(key) DO UPDATE SET value = excluded.value", (key, str(value)))

    def signup_open(self):
        return self.get_setting("signup_open", "1") == "1"

    # Users.
    def validate_new_user(self, username, email, password):
        """Returns a dict of field -> [error], in the format Interface's sign-up dialog understands."""
        errors = {}
        if not USERNAME_RE.match(username or ""):
            errors["username"] = ["must be 2-30 characters: letters, numbers, '_' or '.'"]
        elif self.user_by_name(username):
            errors["username"] = ["is already taken"]
        if email and "@" not in email:
            errors["email"] = ["is invalid"]
        if not password or len(password) < 6:
            errors["password"] = ["must be at least 6 characters"]
        return errors

    def create_user(self, username, email, password, is_admin=False):
        self.execute("INSERT INTO users(username, email, pw_hash, is_admin, created) VALUES(?, ?, ?, ?, ?)",
                     (username, email or "", hash_password(password), 1 if is_admin else 0, time.time()))
        return self.user_by_name(username)

    def user_by_name(self, username):
        return self.one("SELECT * FROM users WHERE username = ?", (username,))

    def user_by_id(self, user_id):
        return self.one("SELECT * FROM users WHERE id = ?", (user_id,))

    def authenticate(self, username, password):
        user = self.user_by_name(username or "")
        if user and not user["disabled"] and check_password(password or "", user["pw_hash"]):
            return user
        return None

    def set_password(self, user_id, password):
        self.execute("UPDATE users SET pw_hash = ? WHERE id = ?", (hash_password(password), user_id))
        # Force every client to log in again with the new password.
        self.execute("DELETE FROM tokens WHERE user_id = ?", (user_id,))

    # Tokens.
    def issue_token(self, user_id, kind, lifetime):
        token = secrets.token_urlsafe(32)
        csrf = secrets.token_urlsafe(16) if kind == "web" else ""
        self.execute("INSERT INTO tokens(token_hash, user_id, kind, expires, csrf) VALUES(?, ?, ?, ?, ?)",
                     (hash_token(token), user_id, kind, time.time() + lifetime, csrf))
        return token, csrf

    def token_user(self, token, kind):
        """Returns (user, token row) for a valid token of the given kind, else (None, None)."""
        if not token:
            return None, None
        row = self.one("SELECT * FROM tokens WHERE token_hash = ? AND kind = ?", (hash_token(token), kind))
        if not row or row["expires"] < time.time():
            return None, None
        user = self.user_by_id(row["user_id"])
        if not user or user["disabled"]:
            return None, None
        return user, row

    def revoke_token(self, token):
        self.execute("DELETE FROM tokens WHERE token_hash = ?", (hash_token(token),))

    def purge_expired(self):
        self.execute("DELETE FROM tokens WHERE expires < ?", (time.time(),))

    def oauth_tokens(self, user):
        access, _ = self.issue_token(user["id"], "access", ACCESS_TOKEN_LIFETIME)
        refresh, _ = self.issue_token(user["id"], "refresh", REFRESH_TOKEN_LIFETIME)
        return {
            "access_token": access,
            "token_type": "Bearer",
            "expires_in": ACCESS_TOKEN_LIFETIME,
            "refresh_token": refresh,
            "scope": "owner",
            "created_at": int(time.time()),
        }


def is_online(user):
    return time.time() - user["last_seen"] < ONLINE_WINDOW


def ago(timestamp):
    if not timestamp:
        return "never"
    seconds = int(time.time() - timestamp)
    for unit, size in (("d", 86400), ("h", 3600), ("m", 60)):
        if seconds >= size:
            return "%d%s ago" % (seconds // size, unit)
    return "%ds ago" % seconds


# ---------------------------------------------------------------------------------------------------------------------
# Web pages
# ---------------------------------------------------------------------------------------------------------------------

CSS = """
body { font-family: system-ui, sans-serif; background: #1e1e1e; color: #ddd; margin: 0; }
header { background: #2d2d30; padding: 10px 24px; display: flex; gap: 18px; align-items: center; }
header b { color: #4fc1ff; margin-right: auto; }
a { color: #4fc1ff; } main { max-width: 980px; margin: 24px auto; padding: 0 16px; }
.card { background: #252526; border: 1px solid #3c3c3c; border-radius: 6px; padding: 16px 20px; margin-bottom: 18px; }
input, select { background: #1e1e1e; color: #ddd; border: 1px solid #555; border-radius: 4px; padding: 6px 8px; }
button { background: #0e639c; color: #fff; border: 0; border-radius: 4px; padding: 6px 12px; cursor: pointer; }
button.danger { background: #a1260d; } button.plain { background: #3c3c3c; }
table { width: 100%; border-collapse: collapse; } td, th { padding: 6px 8px; border-bottom: 1px solid #3c3c3c; text-align: left; }
.ok { color: #4ec94e; } .off { color: #888; } .err { color: #f48771; } .msg { color: #4ec94e; }
form.inline { display: inline; } code { background: #111; padding: 2px 5px; border-radius: 3px; }
label { display: inline-block; min-width: 90px; }
"""


def page(title, body, user=None, message="", error=""):
    nav = '<a href="/">Home</a>'
    if user:
        nav += ' <a href="/account">%s</a>' % html.escape(user["username"])
        if user["is_admin"]:
            nav += ' <a href="/admin">Admin</a>'
        nav += ' <a href="/logout">Log out</a>'
    notices = ""
    if message:
        notices += '<p class="msg">%s</p>' % html.escape(message)
    if error:
        notices += '<p class="err">%s</p>' % html.escape(error)
    return ("<!DOCTYPE html><html><head><meta charset='utf-8'><title>%s - Overte Mini Metaverse</title>"
            "<style>%s</style></head><body><header><b>Overte Mini Metaverse</b>%s</header>"
            "<main>%s%s</main></body></html>") % (html.escape(title), CSS, nav, notices, body)


# ---------------------------------------------------------------------------------------------------------------------
# HTTP handler
# ---------------------------------------------------------------------------------------------------------------------


def _der_len(n):
    if n < 0x80:
        return bytes([n])
    raw = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(raw)]) + raw


def spki_public_key(b64_key):
    """Interface uploads an RSA key as PKCS#1 (i2d_RSAPublicKey) but the domain-server
    reads it with d2i_RSA_PUBKEY, which wants SubjectPublicKeyInfo. Wrap it if needed."""
    der = base64.b64decode(b64_key)
    # Already SPKI: SEQUENCE { SEQUENCE { OID rsaEncryption ... } ... }
    if b"\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01" in der[:24]:
        return b64_key
    algorithm = bytes.fromhex("300d06092a864886f70d0101010500")
    bit_string = b"\x03" + _der_len(len(der) + 1) + b"\x00" + der
    body = algorithm + bit_string
    return base64.b64encode(b"\x30" + _der_len(len(body)) + body).decode()

class Handler(BaseHTTPRequestHandler):
    server_version = "OverteMiniMetaverse/1.0"
    store = None        # set in main()
    base_path = ""
    public_url = ""

    # --- plumbing ---

    def log_message(self, fmt, *args):
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))

    def read_body(self):
        length = int(self.headers.get("Content-Length") or 0)
        if length > MAX_BODY:
            raise ValueError("request too large")
        return self.rfile.read(length) if length else b""

    def send(self, status, body, content_type="application/json", headers=None):
        data = body.encode() if isinstance(body, str) else body
        self.send_response(status)
        self.send_header("Content-Type", content_type + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(data)

    def json(self, status, obj):
        self.send(status, json.dumps(obj))

    def success(self, data=None):
        self.json(200, {"status": "success", "data": data if data is not None else {}})

    def fail(self, status, message, data=None):
        self.json(status, {"status": "fail", "error": message, "data": data if data is not None else {}})

    def html(self, status, content, headers=None):
        self.send(status, content, "text/html", headers)

    def redirect(self, location, headers=None):
        headers = dict(headers or {})
        headers["Location"] = location
        self.send(303, "", "text/plain", headers)

    def route_path(self):
        path = urlsplit(self.path).path
        if self.base_path and path.startswith(self.base_path):
            path = path[len(self.base_path):] or "/"
        return path.rstrip("/") or "/"

    def query_args(self):
        return {k: v[-1] for k, v in parse_qs(urlsplit(self.path).query).items()}

    def bearer_user(self):
        header = self.headers.get("Authorization", "")
        token = header[7:].strip() if header.lower().startswith("bearer ") else self.query_args().get("access_token")
        user, _ = self.store.token_user(token, "access")
        return user

    def json_body(self):
        body = self.read_body()
        if not body:
            return {}
        try:
            obj = json.loads(body)
            return obj if isinstance(obj, dict) else {}
        except ValueError:
            return {}

    def form_body(self):
        return {k: v[-1] for k, v in parse_qs(self.read_body().decode("utf-8", "replace")).items()}

    def multipart_body(self):
        """Parses multipart/form-data into {name: bytes}."""
        content_type = self.headers.get("Content-Type", "")
        body = self.read_body()
        message = email.parser.BytesParser(policy=email.policy.HTTP).parsebytes(
            b"Content-Type: " + content_type.encode() + b"\r\n\r\n" + body)
        fields = {}
        if message.is_multipart():
            for part in message.iter_parts():
                name = part.get_param("name", header="content-disposition")
                if name:
                    fields[name] = part.get_payload(decode=True) or b""
        return fields

    # Web session (cookie) helpers.
    def web_session(self):
        cookie = SimpleCookie(self.headers.get("Cookie", ""))
        token = cookie["mmv_session"].value if "mmv_session" in cookie else None
        return self.store.token_user(token, "web") + (token,)

    def session_cookie(self, token, max_age):
        secure = "; Secure" if self.is_https() else ""
        return "mmv_session=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%d%s" % (token, max_age, secure)

    def is_https(self):
        # Behind a TLS reverse proxy (Caddy, nginx) the proxy tells us the original scheme.
        return self.headers.get("X-Forwarded-Proto", "").lower() == "https"

    # --- dispatch ---

    def do_GET(self):
        self.dispatch("GET")

    def do_POST(self):
        self.dispatch("POST")

    def do_PUT(self):
        self.dispatch("PUT")

    def do_DELETE(self):
        self.dispatch("DELETE")

    def dispatch(self, method):
        path = self.route_path()
        try:
            if path.startswith("/api/") or path.startswith("/oauth/"):
                self.api(method, path)
            else:
                self.web(method, path)
        except ValueError as error:
            self.fail(400, str(error))
        except Exception as error:  # keep the server alive, report the problem
            self.log_message("error handling %s %s: %r", method, path, error)
            self.fail(500, "internal error")

    # --- metaverse API (used by Interface and domain-server) ---

    def api(self, method, path):
        store = self.store

        if path == "/oauth/token" and method == "POST":
            form = self.form_body()
            grant = form.get("grant_type")
            if grant == "password":
                user = store.authenticate(form.get("username"), form.get("password"))
                if not user:
                    return self.json(401, {"error": "invalid_grant",
                                           "error_description": "Invalid username or password"})
            elif grant == "refresh_token":
                user, row = store.token_user(form.get("refresh_token"), "refresh")
                if not user:
                    return self.json(401, {"error": "invalid_grant", "error_description": "Invalid refresh token"})
                store.revoke_token(form.get("refresh_token"))
            else:
                return self.json(400, {"error": "unsupported_grant_type"})
            store.purge_expired()
            return self.json(200, store.oauth_tokens(user))

        if path == "/api/v1/users" and method == "POST":
            if not store.signup_open():
                return self.fail(403, "sign-up is closed", {"username": ["cannot be registered: sign-up is closed"]})
            info = self.json_body().get("user") or {}
            username, email_address, password = info.get("username"), info.get("email", ""), info.get("password")
            errors = store.validate_new_user(username, email_address, password)
            if errors:
                return self.fail(400, "invalid user", errors)
            user = store.create_user(username, email_address, password)
            return self.success({"user": {"username": user["username"]}})

        if path == "/api/v1/users" and method == "GET":
            if not self.bearer_user():
                return self.fail(401, "not authorized")
            users = []
            for user in store.query("SELECT * FROM users WHERE disabled = 0 ORDER BY username COLLATE NOCASE"):
                users.append({
                    "username": user["username"],
                    "online": is_online(user),
                    "connection": "connection",
                    "location": json.loads(user["location"]) if is_online(user) else {},
                    "images": {"thumbnail": "", "hero": "", "tiny": ""},
                })
            return self.success({"users": users, "current_page": 1, "total_pages": 1, "total_entries": len(users)})

        match = re.fullmatch(r"/api/v1/users/([^/]+)/public_key", path)
        if match and method == "GET":
            user = store.user_by_name(match.group(1))
            if not user or not user["public_key"]:
                return self.fail(404, "no public key for that user")
            return self.success({"public_key": spki_public_key(user["public_key"]), "username": user["username"]})

        match = re.fullmatch(r"/api/v1/users/([^/]+)/location", path)
        if match and method == "GET":
            user = store.user_by_name(match.group(1))
            if not user or not is_online(user):
                return self.fail(404, "user is offline")
            return self.success({"location": json.loads(user["location"])})

        # Everything under /api/v1/user/ needs a logged in user, except the anonymous heartbeat.
        if path.startswith("/api/v1/user/"):
            user = self.bearer_user()
            if path == "/api/v1/user/heartbeat" and method == "PUT":
                session_id = str(uuid.uuid4())
                if user:
                    session_id = user["session_id"] or session_id
                    store.execute("UPDATE users SET last_seen = ?, session_id = ? WHERE id = ?",
                                  (time.time(), session_id, user["id"]))
                self.read_body()
                return self.success({"session_id": session_id})
            if not user:
                return self.fail(401, "not authorized")

            if path == "/api/v1/user/profile" and method == "GET":
                return self.success({"user": {
                    "username": user["username"],
                    "email": user["email"],
                    "roles": ["admin"] if user["is_admin"] else [],
                    "xmpp_password": "",
                    "discourse_api_key": "",
                }})
            if path == "/api/v1/user/location" and method == "PUT":
                location = self.json_body().get("location") or {}
                session_id = user["session_id"] or str(uuid.uuid4())
                store.execute("UPDATE users SET location = ?, last_seen = ?, session_id = ? WHERE id = ?",
                              (json.dumps(location), time.time(), session_id, user["id"]))
                return self.success({"session_id": session_id})
            if path == "/api/v1/user/location" and method == "DELETE":
                store.execute("UPDATE users SET location = '{}', last_seen = 0 WHERE id = ?", (user["id"],))
                return self.success()
            if path == "/api/v1/user/public_key" and method == "PUT":
                key = self.multipart_body().get("public_key")
                if not key:
                    return self.fail(400, "missing public_key")
                store.execute("UPDATE users SET public_key = ? WHERE id = ?",
                              (base64.b64encode(key).decode(), user["id"]))
                return self.success()
            if path == "/api/v1/user/locker" and method == "GET":
                return self.success(json.loads(user["locker"]))
            if path == "/api/v1/user/locker" and method in ("PUT", "POST"):
                locker = self.json_body().get("locker") or {}
                store.execute("UPDATE users SET locker = ? WHERE id = ?", (json.dumps(locker), user["id"]))
                return self.success()
            if path in ("/api/v1/user/friends", "/api/v1/user/places") and method == "GET":
                return self.success({"friends": [], "places": []})

        self.fail(404, "not found")

    # --- web interface ---

    def web(self, method, path):
        user, session, token = self.web_session()
        form = self.form_body() if method == "POST" else {}
        args = self.query_args()

        # Every state-changing form carries the session's CSRF token (login/register have no session yet).
        if method == "POST" and path not in ("/login", "/register"):
            if not session or not hmac.compare_digest(form.get("csrf", ""), session["csrf"]):
                return self.html(403, page("Forbidden", "<p>Session expired. <a href='/'>Log in again</a>.</p>"))

        if path == "/" and method == "GET":
            return self.home(user, args)
        if path == "/login" and method == "POST":
            found = self.store.authenticate(form.get("username"), form.get("password"))
            if not found:
                return self.redirect("/?error=Invalid+username+or+password")
            new_token, _ = self.store.issue_token(found["id"], "web", WEB_SESSION_LIFETIME)
            target = "/admin" if found["is_admin"] else "/account"
            return self.redirect(target, {"Set-Cookie": self.session_cookie(new_token, WEB_SESSION_LIFETIME)})
        if path == "/register" and method == "POST":
            if not self.store.signup_open():
                return self.redirect("/?error=Sign-up+is+closed")
            errors = self.store.validate_new_user(form.get("username"), form.get("email"), form.get("password"))
            if errors:
                text = "; ".join("%s %s" % (field, msgs[0]) for field, msgs in errors.items())
                return self.redirect("/?error=" + quote_plus(text))
            self.store.create_user(form["username"], form.get("email"), form["password"])
            return self.redirect("/?message=Account+created.+You+can+now+log+in.")
        if path == "/logout":
            if token:
                self.store.revoke_token(token)
            return self.redirect("/", {"Set-Cookie": self.session_cookie("", 0)})

        if not user:
            return self.redirect("/?error=Please+log+in")

        if path == "/account":
            return self.account(method, user, session, form, args)
        if path.startswith("/admin"):
            if not user["is_admin"]:
                return self.html(403, page("Forbidden", "<p>Administrators only.</p>", user))
            return self.admin(method, path, user, session, form, args)
        self.html(404, page("Not found", "<p>Page not found.</p>", user))

    def home(self, user, args):
        base = self.public_url or ("%s://%s%s" % ("https" if self.is_https() else "http",
                                                  self.headers.get("Host", "localhost"), self.base_path))
        online = self.store.one("SELECT COUNT(*) AS n FROM users WHERE last_seen > ?",
                                (time.time() - ONLINE_WINDOW,))["n"]
        total = self.store.one("SELECT COUNT(*) AS n FROM users")["n"]
        body = ("<div class='card'><h2>Welcome</h2><p>%d registered users, %d online now.</p>"
                "<p>To log in from Overte Interface, start it with the environment variable<br>"
                "<code>HIFI_METAVERSE_URL=%s</code></p></div>") % (total, online, html.escape(base))
        if not user:
            body += ("<div class='card'><h3>Log in</h3><form method='post' action='/login'>"
                     "<p><label>Username</label> <input name='username' required></p>"
                     "<p><label>Password</label> <input name='password' type='password' required></p>"
                     "<button>Log in</button></form></div>")
            if self.store.signup_open():
                body += ("<div class='card'><h3>Create an account</h3><form method='post' action='/register'>"
                         "<p><label>Username</label> <input name='username' required></p>"
                         "<p><label>Email</label> <input name='email' type='email'></p>"
                         "<p><label>Password</label> <input name='password' type='password' minlength='6' required></p>"
                         "<button>Sign up</button></form></div>")
        self.html(200, page("Home", body, user, args.get("message", ""), args.get("error", "")))

    def account(self, method, user, session, form, args):
        if method == "POST":
            if not check_password(form.get("current", ""), user["pw_hash"]):
                return self.redirect("/account?error=Current+password+is+wrong")
            if len(form.get("new", "")) < 6:
                return self.redirect("/account?error=New+password+must+be+at+least+6+characters")
            self.store.set_password(user["id"], form["new"])
            return self.redirect("/?message=Password+changed.+Please+log+in+again.",
                                 {"Set-Cookie": self.session_cookie("", 0)})
        location = json.loads(user["location"])
        body = ("<div class='card'><h2>%s</h2><p>Status: %s<br>Last seen: %s<br>Location: %s<br>"
                "Public key: %s</p></div>") % (
            html.escape(user["username"]),
            "<span class='ok'>online</span>" if is_online(user) else "<span class='off'>offline</span>",
            ago(user["last_seen"]), html.escape(location.get("path", "-") if is_online(user) else "-"),
            "uploaded" if user["public_key"] else "none yet (log in from Interface)")
        body += ("<div class='card'><h3>Change password</h3><form method='post'>"
                 "<input type='hidden' name='csrf' value='%s'>"
                 "<p><label>Current</label> <input name='current' type='password' required></p>"
                 "<p><label>New</label> <input name='new' type='password' minlength='6' required></p>"
                 "<button>Change password</button></form></div>") % session["csrf"]
        self.html(200, page("Account", body, user, args.get("message", ""), args.get("error", "")))

    def admin(self, method, path, user, session, form, args):
        store = self.store
        if method == "POST":
            action = form.get("action")
            target = store.user_by_id(int(form.get("id") or 0)) if form.get("id") else None
            if action == "create":
                errors = store.validate_new_user(form.get("username"), form.get("email"), form.get("password"))
                if errors:
                    text = "; ".join("%s %s" % (f, m[0]) for f, m in errors.items())
                    return self.redirect("/admin?error=" + quote_plus(text))
                store.create_user(form["username"], form.get("email"), form["password"], form.get("is_admin") == "1")
                return self.redirect("/admin?message=User+created")
            if action == "signup":
                store.set_setting("signup_open", "1" if form.get("open") == "1" else "0")
                return self.redirect("/admin?message=Sign-up+setting+saved")
            if not target:
                return self.redirect("/admin?error=Unknown+user")
            if target["id"] == user["id"] and action in ("delete", "disable", "demote"):
                return self.redirect("/admin?error=You+cannot+do+that+to+your+own+account")
            if action == "password":
                if len(form.get("password", "")) < 6:
                    return self.redirect("/admin?error=Password+must+be+at+least+6+characters")
                store.set_password(target["id"], form["password"])
            elif action == "promote":
                store.execute("UPDATE users SET is_admin = 1 WHERE id = ?", (target["id"],))
            elif action == "demote":
                store.execute("UPDATE users SET is_admin = 0 WHERE id = ?", (target["id"],))
            elif action == "disable":
                store.execute("UPDATE users SET disabled = 1 WHERE id = ?", (target["id"],))
                store.execute("DELETE FROM tokens WHERE user_id = ?", (target["id"],))
            elif action == "enable":
                store.execute("UPDATE users SET disabled = 0 WHERE id = ?", (target["id"],))
            elif action == "logout":
                store.execute("DELETE FROM tokens WHERE user_id = ?", (target["id"],))
            elif action == "delete":
                store.execute("DELETE FROM users WHERE id = ?", (target["id"],))
            else:
                return self.redirect("/admin?error=Unknown+action")
            return self.redirect("/admin?message=" + quote_plus("%s: %s done" % (target["username"], action)))

        csrf = "<input type='hidden' name='csrf' value='%s'>" % session["csrf"]

        def button(target, action, label, css=""):
            confirm = " onclick=\"return confirm('%s %s?')\"" % (label, html.escape(target["username"])) \
                if action in ("delete", "disable", "logout") else ""
            return ("<form class='inline' method='post'>%s<input type='hidden' name='id' value='%d'>"
                    "<input type='hidden' name='action' value='%s'><button class='%s'%s>%s</button></form> ") % (
                csrf, target["id"], action, css, confirm, label)

        rows = ""
        for target in store.query("SELECT * FROM users ORDER BY username COLLATE NOCASE"):
            location = json.loads(target["location"])
            status = ("<span class='err'>disabled</span>" if target["disabled"] else
                      "<span class='ok'>online</span>" if is_online(target) else "<span class='off'>offline</span>")
            actions = button(target, "demote" if target["is_admin"] else "promote",
                             "Remove admin" if target["is_admin"] else "Make admin", "plain")
            actions += button(target, "enable" if target["disabled"] else "disable",
                              "Enable" if target["disabled"] else "Disable", "plain")
            actions += button(target, "logout", "Log out", "plain")
            actions += button(target, "delete", "Delete", "danger")
            actions += ("<form class='inline' method='post'>%s<input type='hidden' name='id' value='%d'>"
                        "<input type='hidden' name='action' value='password'>"
                        "<input name='password' type='password' placeholder='new password' size='12' minlength='6' required>"
                        " <button class='plain'>Set</button></form>") % (csrf, target["id"])
            rows += "<tr><td>%s%s<br><small>%s</small></td><td>%s<br><small>%s</small></td><td>%s</td><td>%s</td></tr>" % (
                html.escape(target["username"]), " <b>(admin)</b>" if target["is_admin"] else "",
                html.escape(target["email"]), status, ago(target["last_seen"]),
                html.escape(location.get("path", "")) if is_online(target) else "", actions)

        signup_open = store.signup_open()
        body = ("<div class='card'><h2>Users</h2><table><tr><th>User</th><th>Status</th><th>Location</th>"
                "<th>Actions</th></tr>%s</table></div>") % rows
        body += ("<div class='card'><h3>Add user</h3><form method='post'>%s<input type='hidden' name='action' value='create'>"
                 "<input name='username' placeholder='username' required> "
                 "<input name='email' type='email' placeholder='email (optional)'> "
                 "<input name='password' type='password' placeholder='password' minlength='6' required> "
                 "<select name='is_admin'><option value='0'>user</option><option value='1'>admin</option></select> "
                 "<button>Create</button></form></div>") % csrf
        body += ("<div class='card'><h3>Settings</h3><form method='post'>%s<input type='hidden' name='action' value='signup'>"
                 "Public sign-up (web and Interface): <select name='open'><option value='1'%s>open</option>"
                 "<option value='0'%s>closed</option></select> <button>Save</button></form></div>") % (
            csrf, " selected" if signup_open else "", "" if signup_open else " selected")
        self.html(200, page("Admin", body, user, args.get("message", ""), args.get("error", "")))


# ---------------------------------------------------------------------------------------------------------------------
# Command line
# ---------------------------------------------------------------------------------------------------------------------

def read_password(args):
    if args.password:
        return args.password
    first = getpass.getpass("Password: ")
    if first != getpass.getpass("Repeat password: "):
        sys.exit("Passwords do not match")
    return first


def main():
    parser = argparse.ArgumentParser(description="Small login (metaverse) server for Overte.")
    parser.add_argument("--db", default="mini-metaverse.db", help="SQLite database file (default: %(default)s)")
    sub = parser.add_subparsers(dest="command")

    serve = sub.add_parser("serve", help="run the server (default)")
    serve.add_argument("--host", default="0.0.0.0")
    serve.add_argument("--port", type=int, default=9400)
    serve.add_argument("--base-path", default="", help="URL path prefix, e.g. /server")
    serve.add_argument("--public-url", default="", help="URL shown to users for HIFI_METAVERSE_URL")

    add = sub.add_parser("adduser", help="create a user")
    add.add_argument("username")
    add.add_argument("--email", default="")
    add.add_argument("--password", help="password (prompted for if omitted)")
    add.add_argument("--admin", action="store_true", help="give the user admin rights")

    passwd = sub.add_parser("passwd", help="set a user's password")
    passwd.add_argument("username")
    passwd.add_argument("--password", help="password (prompted for if omitted)")

    sub.add_parser("list", help="list users")

    args = parser.parse_args()
    store = Store(args.db)

    if args.command == "adduser":
        password = read_password(args)
        errors = store.validate_new_user(args.username, args.email, password)
        if errors:
            sys.exit("; ".join("%s %s" % (f, m[0]) for f, m in errors.items()))
        store.create_user(args.username, args.email, password, args.admin)
        print("Created %s%s" % (args.username, " (admin)" if args.admin else ""))
        return
    if args.command == "passwd":
        user = store.user_by_name(args.username)
        if not user:
            sys.exit("No such user")
        store.set_password(user["id"], read_password(args))
        print("Password changed for %s" % user["username"])
        return
    if args.command == "list":
        for user in store.query("SELECT * FROM users ORDER BY username COLLATE NOCASE"):
            print("%-24s %-6s %-9s last seen %s" % (user["username"], "admin" if user["is_admin"] else "",
                                                    "disabled" if user["disabled"] else "", ago(user["last_seen"])))
        return

    host = getattr(args, "host", "0.0.0.0")
    port = getattr(args, "port", 9400)
    Handler.store = store
    Handler.base_path = getattr(args, "base_path", "").rstrip("/")
    Handler.public_url = getattr(args, "public_url", "")
    if not store.one("SELECT id FROM users WHERE is_admin = 1"):
        print("No admin account yet. Create one with:  %s adduser <name> --admin" % sys.argv[0])
    server = ThreadingHTTPServer((host, port), Handler)
    print("Overte mini metaverse listening on http://%s:%d%s" % (host, port, Handler.base_path))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
