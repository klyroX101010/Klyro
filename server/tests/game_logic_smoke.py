import hashlib, http.client, json, os, socket, sqlite3, subprocess, sys, tempfile, time, urllib.error, urllib.request

binary, migrations, web_directory = sys.argv[1:4]

def request(base, path, method="GET", body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(base + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=5) as response:
            return response.status, json.loads(response.read())
    except urllib.error.HTTPError as error:
        return error.code, json.loads(error.read())

def open_stream(port, path, token):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=8)
    connection.putrequest("GET", path)
    connection.putheader("Authorization", "Bearer " + token)
    connection.putheader("Accept", "text/event-stream")
    connection.endheaders()
    return connection, connection.getresponse()

def read_state(response, predicate=None):
    event, data = "", []
    while True:
        raw = response.readline()
        assert raw, "stream closed"
        line = raw.decode().rstrip("\r\n")
        if line == "":
            if event == "state" and data:
                state = json.loads("\n".join(data))
                event, data = "", []
                if predicate is None or predicate(state):
                    return state
            else:
                event, data = "", []
            continue
        if line.startswith("event:"):
            event = line[6:].strip()
        elif line.startswith("data:"):
            data.append(line[5:].lstrip())

with socket.socket() as sock:
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
base = f"http://127.0.0.1:{port}"

with tempfile.TemporaryDirectory(prefix="klyro-logic-test-") as data_dir:
    environment = os.environ.copy()
    environment.pop("KLYRO_PORT", None)
    environment["PORT"] = str(port)
    environment["KLYRO_TRUST_FETCH"] = "0"
    environment["KLYRO_SELF_UPDATE"] = "0"
    db_path = os.path.join(data_dir, "test.sqlite")
    process = subprocess.Popen([
        binary, "--host", "127.0.0.1", "--database", db_path,
        "--migrations", migrations,
        "--asset-directory", os.path.join(data_dir, "assets"),
        "--web-directory", web_directory,
        "--public-base-url", "https://klyro.test",
    ], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, env=environment)
    try:
        for _ in range(100):
            if process.poll() is not None:
                raise RuntimeError(process.stderr.read().decode())
            try:
                if request(base, "/health")[0] == 200:
                    break
            except Exception:
                time.sleep(0.05)
        else:
            raise RuntimeError("server not healthy")

        tokens = ["a" * 64, "b" * 64]
        user_ids = []
        connection = sqlite3.connect(db_path)
        now = "2026-12-27T00:00:00.000Z"
        for index, (name, token) in enumerate(zip(("logic_owner", "logic_guest"), tokens)):
            connection.execute(
                "INSERT INTO users(username, display_name, password_salt, password_hash, role, created_at) "
                "VALUES(?, ?, 'salt', 'hash', ?, ?)",
                (name, name, "admin" if index == 0 else "user", now),
            )
            uid = connection.execute("SELECT id FROM users WHERE username = ?", (name,)).fetchone()[0]
            user_ids.append(uid)
            connection.execute(
                "INSERT INTO sessions(token_hash, user_id, expires_at, created_at) VALUES(?, ?, ?, ?)",
                (hashlib.sha256(token.encode()).hexdigest(), uid, "2099-01-01T00:00:00.000Z", now),
            )
        connection.commit()
        connection.close()

        owner, guest = tokens
        status, game = request(base, "/api/v1/games", "POST",
                               {"name": "Logic Test", "genre": "Studio", "maxPlayers": 4}, owner)
        assert status == 201, (status, game)
        game_id = game["id"]
        share_code = game.get("shareCode", "")
        assert len(share_code) == 8 and share_code.isalnum(), game
        assert share_code == share_code.upper(), game
        assert game.get("shareLink") == "https://klyro.test/game/" + share_code, game

        status, listing = request(base, "/api/v1/games")
        assert status == 200, (status, listing)
        listed = next(item for item in listing["games"] if item["id"] == game_id)
        assert listed.get("shareCode") == share_code, listed
        assert listed.get("shareLink") == game.get("shareLink"), listed

        status, looked_up = request(base, "/api/v1/games/code/" + share_code.lower())
        assert status == 200 and looked_up["game"]["id"] == game_id, (status, looked_up)
        assert looked_up["game"]["shareLink"] == game.get("shareLink"), looked_up
        status, missing_code = request(base, "/api/v1/games/code/ZZZZZZZZ")
        assert status == 404, (status, missing_code)
        with urllib.request.urlopen(base + "/game/" + share_code, timeout=5) as page:
            shared_page = page.read().decode()
            assert page.status == 200 and "game-code" in shared_page, page.status
        status, api_index = request(base, "/api/v1")
        assert api_index["gameShare"]["code"] == "/api/v1/games/code/:code", api_index

        script = "\n".join([
            'after(1, "moveDoor")',
            'onTouch("Door", "openDoor")',
            'function("moveDoor")',
            'move("Door", 3, 0, 0)',
            'print("door moved")',
            'end()',
            'function("openDoor")',
            'color("Door", 1, 0, 0)',
            'move("Door", 3, 1, 6)',
            'print("opened")',
            'end()',
            'print("welcome")',
        ])
        def project(text):
            return {
                "version": 1, "name": "Logic Test", "description": "", "script": text,
                "parts": [
                    {"name": "Spawn", "position": [0, 0, 0], "size": [4, 1, 4],
                     "rotation": [0, 0, 0], "color": [0.2, 0.7, 0.3], "kind": "Spawn", "damage": 0},
                    {"name": "Door", "position": [3, 1, 0], "size": [2, 2, 2],
                     "rotation": [0, 0, 0], "color": [0.2, 0.5, 0.9], "kind": "Part", "damage": 0},
                ],
            }

        status, saved = request(base, f"/api/v1/games/{game_id}/project", "PUT", {"project": project(script)}, owner)
        assert status == 200, (status, saved)

        status, bad = request(base, f"/api/v1/games/{game_id}/project", "PUT",
                              {"project": project('nonsense("x")')}, owner)
        assert status == 400 and "KlyroScript" in bad.get("error", ""), (status, bad)

        status, joined = request(base, f"/api/v1/games/{game_id}/join", "POST", {}, owner)
        assert status == 200, (status, joined)
        assert joined["spawn"] == [0, 0.5, 0], joined
        assert joined["sceneRevision"] == 2, joined
        door = next(p for p in joined["scene"]["parts"] if p["name"] == "Door")
        assert door["position"] == [3, 1, 0], door
        player = next(p for p in joined["players"] if p["x"] == 0 and p["y"] == 0.5), joined
        assert player, joined["players"]

        conn, stream = open_stream(port, f"/api/v1/games/{game_id}/events", owner)
        assert stream.status == 200, stream.status
        state = read_state(stream)
        assert state["sceneRevision"] == 2, state
        assert [log["text"] for log in state.get("logs", [])] == ["welcome"], state
        door = next(p for p in state["scene"]["parts"] if p["name"] == "Door")
        assert door["position"] == [3, 1, 0], door

        state = read_state(stream, lambda item: "logs" in item and
                           any(log["text"] == "door moved" for log in item["logs"]))
        assert state["sceneRevision"] == 3, state
        door = next(p for p in state["scene"]["parts"] if p["name"] == "Door")
        assert door["position"] == [3, 0, 0], door

        status, joined2 = request(base, f"/api/v1/games/{game_id}/join", "POST", {}, guest)
        assert status == 200 and joined2["sceneRevision"] == 3, (status, joined2)
        assert next(p for p in joined2["scene"]["parts"] if p["name"] == "Door")["position"] == [3, 0, 0]
        state = read_state(stream, lambda item: len(item["players"]) == 2)
        assert state["sceneRevision"] == 3, state

        # Walk next to the Door, then check that a direct path across it is
        # rejected by the server wall check.
        time.sleep(0.2)
        status, walked = request(base, f"/api/v1/games/{game_id}/sync", "POST",
                                 {"x": 1.5, "y": 0.5, "z": 0, "yaw": 0}, guest)
        assert status == 200, (status, walked)
        time.sleep(0.5)
        status, blocked = request(base, f"/api/v1/games/{game_id}/sync", "POST",
                                  {"x": 4.5, "y": 0.5, "z": 0, "yaw": 0}, guest)
        assert status == 400 and blocked.get("code") == "movement_rejected", (status, blocked)
        assert blocked.get("error") == "Player movement passed through a wall", blocked
        assert blocked.get("position") == [1.5, 0.5, 0], blocked
        status, anticheat = request(base, "/api/v1/admin/anticheat/events", token=owner)
        assert status == 200, (status, anticheat)
        movement_events = [event for event in anticheat["events"]
                           if event["eventType"] == "suspicious_movement"
                           and event["userId"] == user_ids[1]
                           and event["gameId"] == game_id]
        assert len(movement_events) == 1, movement_events
        assert "Door" in movement_events[0]["details"], movement_events[0]
        assert movement_events[0]["status"] == "open", movement_events[0]

        # Jump onto the top of the Door to trigger its touch event.
        time.sleep(0.15)
        status, jumped = request(base, f"/api/v1/games/{game_id}/sync", "POST",
                                 {"x": 1.5, "y": 1.2, "z": 0, "yaw": 0,
                                  "onGround": False}, guest)
        assert status == 200, (status, jumped)
        time.sleep(0.1)
        status, touched = request(base, f"/api/v1/games/{game_id}/sync", "POST",
                                  {"x": 2.5, "y": 1.0, "z": 0, "yaw": 0}, guest)
        assert status == 200, (status, touched)
        state = read_state(stream, lambda item: "logs" in item and
                           any(log["text"] == "opened" for log in item["logs"]))
        assert state["sceneRevision"] == 4, state
        door = next(p for p in state["scene"]["parts"] if p["name"] == "Door")
        assert door["position"] == [3, 1, 6] and door["color"] == [1, 0, 0], door

        new_script = 'move("Door", 7, 1, 0)\nprint("reset")\n'
        status, _ = request(base, f"/api/v1/games/{game_id}/project", "PUT",
                            {"project": project(new_script)}, owner)
        assert status == 200, status
        state = read_state(stream, lambda item: "logs" in item and
                           any(log["text"] == "reset" for log in item["logs"]))
        assert state["sceneRevision"] == 5, state
        assert next(p for p in state["scene"]["parts"] if p["name"] == "Door")["position"] == [7, 1, 0]

        request(base, f"/api/v1/games/{game_id}/leave", "POST", {}, owner)
        request(base, f"/api/v1/games/{game_id}/leave", "POST", {}, guest)
        conn.close()
        time.sleep(0.2)
        status, joined3 = request(base, f"/api/v1/games/{game_id}/join", "POST", {}, owner)
        assert status == 200, (status, joined3)
        assert joined3["sceneRevision"] == 6, joined3
        assert next(p for p in joined3["scene"]["parts"] if p["name"] == "Door")["position"] == [7, 1, 0]

        status, joined4 = request(base, f"/api/v1/games/{game_id}/join", "POST", {}, guest)
        assert status == 200 and joined4["sceneRevision"] == 6, (status, joined4)
        request(base, f"/api/v1/games/{game_id}/leave", "POST", {}, owner)
        request(base, f"/api/v1/games/{game_id}/leave", "POST", {}, guest)

        # Player events, repeating timers, use events, and round resets.
        status, game = request(base, "/api/v1/games", "POST",
                               {"name": "Logic Events", "genre": "Studio", "maxPlayers": 4}, owner)
        assert status == 201, (status, game)
        event_game_id = game["id"]
        event_script = "\n".join([
            'function("joined")',
            'giveCoins(5)',
            'setTeam("Red")',
            'print("joined")',
            'end()',
            'function("left")',
            'print("left")',
            'end()',
            'function("loop")',
            'giveCoins(1)',
            'end()',
            'function("pressed")',
            'giveCoins(10)',
            'setHealth(40)',
            'teleport(1, 2, 3)',
            'print("pressed")',
            'end()',
            'function("finish")',
            'endRound()',
            'end()',
            'onJoin("joined")',
            'onLeave("left")',
            'every(0.2, "loop")',
            'onUse("Button", "pressed")',
            'onClick("Finish", "finish")',
            'print("start")',
        ])
        def event_project(text):
            return {
                "version": 1, "name": "Logic Events", "description": "", "script": text,
                "parts": [
                    {"name": "Spawn", "position": [0, 0, 0], "size": [4, 1, 4],
                     "rotation": [0, 0, 0], "color": [0.2, 0.7, 0.3], "kind": "Spawn",
                     "damage": 0, "material": "Plastic", "texture": "None", "group": ""},
                    {"name": "Button", "position": [3, 1, 0], "size": [2, 2, 2],
                     "rotation": [0, 0, 0], "color": [0.8, 0.3, 0.2], "kind": "Part",
                     "damage": 0, "material": "Neon", "texture": "Checker", "group": ""},
                    {"name": "Finish", "position": [-3, 1, 0], "size": [2, 2, 2],
                     "rotation": [0, 0, 0], "color": [0.9, 0.8, 0.2], "kind": "Part",
                     "damage": 0, "material": "Metal", "texture": "None", "group": ""},
                ],
                "prefabs": [],
            }
        status, saved = request(base, f"/api/v1/games/{event_game_id}/project", "PUT",
                                {"project": event_project(event_script)}, owner)
        assert status == 200, (status, saved)
        bad_event_script = 'function("bad")\nend()\nonClick("Missing", "bad")\n'
        status, bad = request(base, f"/api/v1/games/{event_game_id}/project", "PUT",
                              {"project": event_project(bad_event_script)}, owner)
        assert status == 400 and "KlyroScript" in bad.get("error", ""), (status, bad)

        status, event_join = request(base, f"/api/v1/games/{event_game_id}/join", "POST", {}, owner)
        assert status == 200, (status, event_join)
        assert event_join["playerState"] == {"coins": 5, "health": 100, "team": "Red"}, event_join
        assert event_join["round"] == 1, event_join
        assert "teleport" not in event_join, event_join
        button = next(p for p in event_join["scene"]["parts"] if p["name"] == "Button")
        assert button["material"] == "Neon" and button["texture"] == "Checker", button
        assert button["group"] == "", button

        event_conn, event_stream = open_stream(
            port, f"/api/v1/games/{event_game_id}/events", owner)
        assert event_stream.status == 200, event_stream.status
        state = read_state(event_stream)
        start_logs = [log["text"] for log in state.get("logs", [])]
        assert start_logs == ["start", "joined"], (start_logs, state)
        assert state["playerState"] == {"coins": 5, "health": 100, "team": "Red"}, state

        # The repeating timer adds a coin to players in the room.
        state = read_state(event_stream, lambda item: item.get("playerState", {}).get("coins", 0) >= 6)
        assert state["playerState"]["team"] == "Red", state
        assert state["sceneRevision"] == 2, state

        status, guest_join = request(base, f"/api/v1/games/{event_game_id}/join", "POST", {}, guest)
        assert status == 200, (status, guest_join)
        assert guest_join["playerState"]["coins"] == 5, guest_join
        state = read_state(event_stream, lambda item: len(item["players"]) == 2)
        assert state["playerState"]["team"] == "Red", state

        # Clicking the Button part runs onUse for the player and sends effects.
        status, used = request(base, f"/api/v1/games/{event_game_id}/use", "POST",
                               {"part": "Button"}, owner)
        assert status == 200 and used.get("used") is True, (status, used)
        state = read_state(event_stream, lambda item: any(
            log["text"] == "pressed" for log in item.get("logs", [])))
        assert state["playerState"]["health"] == 40, state
        assert state["playerState"]["team"] == "Red", state
        assert state["playerState"]["coins"] >= 16, state
        assert state["teleport"] == [1, 2, 3], state
        status, teleported = request(base, f"/api/v1/games/{event_game_id}/sync", "POST",
                                     {"x": 1, "y": 2, "z": 3, "yaw": 0}, owner)
        assert status == 200, (status, teleported)
        teleported_player = next(player for player in teleported["players"]
                                 if player["userId"] == user_ids[0])
        assert teleported_player["x"] == 1 and teleported_player["y"] == 2 and teleported_player["z"] == 3, teleported_player
        status, too_fast = request(base, f"/api/v1/games/{event_game_id}/sync", "POST",
                                   {"x": 50, "y": 2, "z": 3, "yaw": 0}, owner)
        assert status == 400 and too_fast.get("code") == "movement_rejected", (status, too_fast)
        assert too_fast.get("error") == "Player movement is too fast", too_fast
        assert too_fast.get("position") == [1, 2, 3], too_fast
        status, missing = request(base, f"/api/v1/games/{event_game_id}/use", "POST",
                                  {"part": "Missing"}, owner)
        assert status == 404, (status, missing)

        # Leave events print for the remaining player.
        status, _ = request(base, f"/api/v1/games/{event_game_id}/leave", "POST", {}, guest)
        assert status == 200, status
        state = read_state(event_stream, lambda item: len(item["players"]) == 1)
        assert any(log["text"] == "left" for log in state.get("logs", [])), state

        # onClick calls endRound(), which resets the scene, logs, and player state.
        status, used = request(base, f"/api/v1/games/{event_game_id}/use", "POST",
                               {"part": "Finish"}, owner)
        assert status == 200 and used.get("used") is True, (status, used)
        state = read_state(event_stream, lambda item: any(
            log["text"] == "Round ended" for log in item.get("logs", [])))
        texts = [log["text"] for log in state.get("logs", [])]
        assert "Round ended" in texts and "start" in texts, (texts, state)
        assert state["sceneRevision"] == 3, state
        assert state["playerState"]["health"] == 100, state
        assert state["playerState"]["team"] == "", state
        assert state["playerState"]["coins"] <= 1, state
        assert state["round"] == 2, state

        request(base, f"/api/v1/games/{event_game_id}/leave", "POST", {}, owner)
        event_conn.close()

        # Share codes open private games, and friends can see a joinable game.
        owner_id, guest_id = user_ids
        status, requested = request(base, f"/api/v1/friends/{guest_id}", "POST", {}, owner)
        assert status in (200, 201), (status, requested)
        status, accepted = request(base, f"/api/v1/friends/{owner_id}/accept", "POST", {}, guest)
        assert status == 200, (status, accepted)
        status, friends_before = request(base, "/api/v1/friends", token=owner)
        assert status == 200, (status, friends_before)
        guest_entry = next(item for item in friends_before["friends"] if item["id"] == guest_id)
        assert guest_entry.get("currentGame") is None, guest_entry

        status, private_game = request(
            base, "/api/v1/games", "POST",
            {"name": "Private Share", "genre": "Studio", "maxPlayers": 4, "isPrivate": True},
            owner,
        )
        assert status == 201, (status, private_game)
        private_id = private_game["id"]
        private_code = private_game["shareCode"]
        status, denied = request(base, f"/api/v1/games/{private_id}/join", "POST", {}, guest)
        assert status == 404, (status, denied)
        status, joined_private = request(
            base, f"/api/v1/games/{private_id}/join", "POST",
            {"code": private_code.lower()}, guest,
        )
        assert status == 200 and joined_private.get("shareCode") == private_code, (status, joined_private)
        time.sleep(0.1)
        status, private_sync = request(
            base, f"/api/v1/games/{private_id}/sync", "POST",
            {"x": 1, "y": 0.5, "z": 8, "yaw": 0.25, "onGround": True}, guest,
        )
        assert status == 200, (status, private_sync)
        private_player = next(p for p in private_sync["players"] if p["userId"] == guest_id)
        assert private_player.get("onGround") is True, private_player
        private_conn, private_stream = open_stream(
            port, f"/api/v1/games/{private_id}/events", guest)
        assert private_stream.status == 200, private_stream.status
        private_state = read_state(private_stream, lambda item: any(
            entry["userId"] == guest_id and entry.get("onGround") is True
            for entry in item.get("players", [])))
        assert private_state["gameId"] == private_id, private_state
        private_conn.close()
        status, friends_playing = request(base, "/api/v1/friends", token=owner)
        assert status == 200, (status, friends_playing)
        guest_entry = next(item for item in friends_playing["friends"] if item["id"] == guest_id)
        assert guest_entry["currentGame"]["id"] == private_id, guest_entry
        assert guest_entry["currentGame"]["name"] == "Private Share", guest_entry
        assert guest_entry["currentGame"]["shareCode"] == private_code, guest_entry
        request(base, f"/api/v1/games/{private_id}/leave", "POST", {}, guest)
        status, friends_after = request(base, "/api/v1/friends", token=owner)
        assert status == 200, (status, friends_after)
        guest_entry = next(item for item in friends_after["friends"] if item["id"] == guest_id)
        assert guest_entry.get("currentGame") is None, guest_entry

        print("GAME_LOGIC_TEST_OK")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
