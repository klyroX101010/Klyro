import hashlib
import base64
import json
import os
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zlib


binary, migrations, web_directory = sys.argv[1:4]


def json_request(base, path, method="GET", body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    data = None if body is None else json.dumps(body).encode()
    request = urllib.request.Request(
        base + path, data=data, headers=headers, method=method
    )
    try:
        with urllib.request.urlopen(request, timeout=3) as response:
            return response.status, json.loads(response.read())
    except urllib.error.HTTPError as error:
        return error.code, json.loads(error.read())


def bytes_request(base, path, payload, token):
    request = urllib.request.Request(
        base + path, data=payload, method="POST",
        headers={"Authorization": "Bearer " + token,
                 "Content-Type": "application/octet-stream"},
    )
    try:
        with urllib.request.urlopen(request, timeout=5) as response:
            return response.status, json.loads(response.read())
    except urllib.error.HTTPError as error:
        body = error.read()
        return error.code, json.loads(body) if body else {}


def content_request(base, path, token):
    request = urllib.request.Request(
        base + path, headers={"Authorization": "Bearer " + token}
    )
    try:
        with urllib.request.urlopen(request, timeout=3) as response:
            return response.status, response.read(), response.headers
    except urllib.error.HTTPError as error:
        return error.code, error.read(), error.headers


def direct_get(url):
    try:
        with urllib.request.urlopen(url, timeout=3) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as error:
        return error.code, error.read()


with socket.socket() as sock:
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
base = "http://127.0.0.1:" + str(port)

with tempfile.TemporaryDirectory(prefix="klyro-assets-test-") as data_dir:
    environment = os.environ.copy()
    environment.pop("KLYRO_PORT", None)
    environment["PORT"] = str(port)
    environment["KLYRO_TRUST_FETCH"] = "0"
    environment["KLYRO_ASSET_PROVIDER"] = "local"
    environment.pop("KLYRO_CDN_URL", None)
    environment.pop("KLYRO_S3_PUBLIC_URL", None)
    environment["KLYRO_INSTANCE_ID"] = "asset-library-test"
    db_path = os.path.join(data_dir, "test.sqlite")
    process = subprocess.Popen(
        [binary, "--host", "127.0.0.1", "--database", db_path,
         "--migrations", migrations,
         "--asset-directory", os.path.join(data_dir, "assets"),
         "--web-directory", web_directory,
         "--public-base-url", base],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, env=environment,
    )
    try:
        for _ in range(100):
            if process.poll() is not None:
                raise RuntimeError(process.stderr.read().decode())
            try:
                if json_request(base, "/health")[0] == 200:
                    break
            except Exception:
                time.sleep(0.05)
        else:
            raise RuntimeError("server not healthy")

        owner_token = "a" * 64
        guest_token = "b" * 64
        now = "2027-01-02T00:00:00.000Z"
        with sqlite3.connect(db_path) as connection:
            for username, token in (("asset_owner", owner_token),
                                    ("asset_guest", guest_token)):
                connection.execute(
                    "INSERT INTO users(username, display_name, password_salt, "
                    "password_hash, role, created_at) "
                    "VALUES(?, ?, 'salt', 'hash', 'user', ?)",
                    (username, username, now),
                )
                user_id = connection.execute(
                    "SELECT id FROM users WHERE username = ?", (username,)
                ).fetchone()[0]
                connection.execute(
                    "INSERT INTO sessions(token_hash, user_id, expires_at, created_at) "
                    "VALUES(?, ?, '2099-01-01T00:00:00.000Z', ?)",
                    (hashlib.sha256(token.encode()).hexdigest(), user_id, now),
                )
            owner_id = connection.execute(
                "SELECT id FROM users WHERE username = 'asset_owner'"
            ).fetchone()[0]
            guest_id = connection.execute(
                "SELECT id FROM users WHERE username = 'asset_guest'"
            ).fetchone()[0]

        assert json_request(base, "/api/v1/assets/library")[0] == 401
        status, bad_type = json_request(
            base, "/api/v1/assets", "POST",
            {"name": "Bad upload", "assetType": "mesh",
             "mimeType": "text/html"}, owner_token,
        )
        assert status == 400, (status, bad_type)
        status, bad_mesh = json_request(
            base, "/api/v1/assets", "POST",
            {"name": "Bad mesh", "assetType": "mesh",
             "sourceFormat": "glTF", "mimeType": "application/vnd.klyro.mesh",
             "metadata": {"payloadEncoding": "zlib+base64",
                          "uncompressedSizeBytes": 107,
                          "vertexCount": 3, "indexCount": 3}},
            owner_token,
        )
        assert status == 400, (status, bad_mesh)

        vertex_records = [
            (0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0),
            (0.5, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 0.0),
            (0.0, 0.5, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0),
        ]
        canonical_mesh = b"".join(struct.pack("<8f", *vertex)
                                  for vertex in vertex_records)
        canonical_mesh += struct.pack("<3I", 0, 1, 2)
        payload = zlib.compress(canonical_mesh)
        digest = hashlib.sha256(payload).hexdigest()

        status, created = json_request(
            base, "/api/v1/assets", "POST",
            {"name": "Triangle mesh", "description": "mesh payload",
             "assetType": "mesh", "sourceFormat": "glTF",
             "mimeType": "application/vnd.klyro.mesh",
             "metadata": {"payloadEncoding": "zlib+base64",
                          "uncompressedSizeBytes": len(canonical_mesh),
                          "vertexCount": 3, "indexCount": 3}},
            owner_token,
        )
        assert status == 201 and created["assetId"] == str(created["id"]), (status, created)
        asset_id = created["id"]
        status, uploaded = bytes_request(
            base, "/api/v1/assets/{}/upload".format(asset_id),
            payload, owner_token,
        )
        assert status == 200 and uploaded["sha256"] == digest, (status, uploaded)
        assert uploaded["sizeBytes"] == len(payload)

        status, library = json_request(
            base, "/api/v1/assets/library", token=owner_token
        )
        assert status == 200 and len(library["assets"]) == 1, (status, library)
        listed = library["assets"][0]
        assert listed["assetId"] == str(asset_id)
        assert listed["sourceFormat"] == "glTF"
        assert listed["mimeType"] == "application/vnd.klyro.mesh"
        assert listed["sizeBytes"] == len(payload) and listed["sha256"] == digest
        assert listed["metadata"]["payloadEncoding"] == "zlib+base64"

        path = "/api/v1/assets/{}/content".format(asset_id)
        status, content, headers = content_request(base, path, owner_token)
        assert status == 200 and content == payload, (status, content)
        assert headers.get_content_type() == "application/vnd.klyro.mesh"
        assert headers.get("X-Content-Type-Options") == "nosniff"
        status, _ = direct_get(uploaded["contentUrl"])
        assert status == 403, status
        legacy_content_url = uploaded["contentUrl"].replace(
            "/assets/", "/assets/assets/", 1
        )
        status, _ = direct_get(legacy_content_url)
        assert status == 403, status
        status, signed = json_request(
            base, "/api/v1/assets/{}/download-url".format(asset_id),
            token=owner_token,
        )
        assert status == 200 and "downloadUrl" in signed, (status, signed)
        status, signed_content = direct_get(signed["downloadUrl"])
        assert status == 200 and signed_content == payload, (
            status, signed["downloadUrl"], signed_content[:256]
        )

        status, denied = json_request(
            base, "/api/v1/assets/library", token=guest_token
        )
        assert status == 200 and denied["assets"] == [], (status, denied)
        status, _, _ = content_request(base, path, guest_token)
        assert status == 403, status

        project_status, project_asset = json_request(
            base, "/api/v1/assets", "POST",
            {"name": "Mesh project", "assetType": "studio-project",
             "sourceFormat": "klyro-json", "mimeType": "application/json",
             "metadata": {"projectVersion": 1}},
            owner_token,
        )
        assert project_status == 201, (project_status, project_asset)
        project_id = project_asset["id"]
        guest_project_status, guest_project_asset = json_request(
            base, "/api/v1/assets", "POST",
            {"name": "Guest mesh project", "assetType": "studio-project",
             "sourceFormat": "klyro-json", "mimeType": "application/json",
             "metadata": {"projectVersion": 1}},
            guest_token,
        )
        assert guest_project_status == 201, (guest_project_status, guest_project_asset)
        guest_project_id = guest_project_asset["id"]
        linked_project = {
            "version": 1, "name": "Linked mesh", "description": "",
            "script": "", "parts": [{
                "name": "Block", "position": [0, 0, 0], "size": [1, 1, 1],
                "rotation": [0, 0, 0], "color": [1, 1, 1],
                "meshName": "Triangle",
            }],
            "meshes": [{
                "assetType": "mesh", "assetId": str(asset_id),
                "name": "Triangle", "sourceFormat": "glTF",
                "mimeType": "application/vnd.klyro.mesh",
                "sizeBytes": len(payload), "sha256": digest,
                "metadata": {
                    "payloadEncoding": "zlib+base64",
                    "uncompressedSizeBytes": len(canonical_mesh),
                    "vertexCount": 3, "indexCount": 3,
                },
                "payload": base64.b64encode(payload).decode(),
            }],
        }
        status, denied_project = bytes_request(
            base, "/api/v1/assets/{}/upload".format(guest_project_id),
            json.dumps(linked_project).encode(), guest_token,
        )
        assert status == 403, (status, denied_project)
        with sqlite3.connect(db_path) as connection:
            connection.execute(
                "INSERT INTO inventory(user_id, asset_id, acquired_at) VALUES(?, ?, ?)",
                (guest_id, asset_id, now),
            )
        status, guest_library = json_request(
            base, "/api/v1/assets/library", token=guest_token
        )
        assert status == 200 and any(
            asset["assetId"] == str(asset_id) for asset in guest_library["assets"]
        ), (status, guest_library)
        status, guest_content, _ = content_request(base, path, guest_token)
        assert status == 200 and guest_content == payload, status
        status, accepted_project = bytes_request(
            base, "/api/v1/assets/{}/upload".format(guest_project_id),
            json.dumps(linked_project).encode(), guest_token,
        )
        assert status == 200, (status, accepted_project)

        invalid_project = {
            "version": 1, "name": "Broken mesh reference", "description": "",
            "script": "", "parts": [{
                "name": "Block", "position": [0, 0, 0], "size": [1, 1, 1],
                "rotation": [0, 0, 0], "color": [1, 1, 1],
                "meshName": "MissingMesh",
            }],
        }
        status, _ = bytes_request(
            base, "/api/v1/assets/{}/upload".format(project_id),
            json.dumps(invalid_project).encode(), owner_token,
        )
        assert status == 400, status

        compressed_mesh = payload
        mesh_hash = digest
        mesh_asset_id = "local-sha256-" + mesh_hash
        valid_project = {
            "version": 1, "name": "Reusable mesh", "description": "",
            "script": "", "parts": [{
                "name": "Block", "position": [0, 0, 0], "size": [1, 1, 1],
                "rotation": [0, 0, 0], "color": [1, 1, 1],
                "meshName": "Triangle",
            }],
            "meshes": [{
                "assetType": "mesh", "assetId": mesh_asset_id,
                "name": "Triangle", "sourceFormat": "glTF",
                "mimeType": "application/vnd.klyro.mesh",
                "sizeBytes": len(compressed_mesh), "sha256": mesh_hash,
                "metadata": {
                    "payloadEncoding": "zlib+base64",
                    "uncompressedSizeBytes": len(canonical_mesh),
                    "vertexCount": 3, "indexCount": 3,
                },
                "payload": base64.b64encode(compressed_mesh).decode(),
            }],
        }
        status, uploaded_project = bytes_request(
            base, "/api/v1/assets/{}/upload".format(project_id),
            json.dumps(valid_project).encode(), owner_token,
        )
        assert status == 200, (status, uploaded_project)

        status, oversized = bytes_request(
            base, "/api/v1/assets/{}/upload".format(asset_id),
            b"x" * (25 * 1024 * 1024 + 1), owner_token,
        )
        assert status == 413, (status, oversized)
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
