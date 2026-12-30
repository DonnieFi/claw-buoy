"""No network: session selection, privacy boundaries and the exact node RPC."""
import io
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import harbour as h

TS = 1_798_641_100_000
NODE = "unit-test-only"
SOURCE = {
    "agentId": "main", "label": "Train café / test|desk; code",
    "displayName": "Secret title from message", "lastMessage": "private text",
    "sessionId": "session-id", "workspaceDir": "/secret/path",
    "status": "running", "hasActiveRun": True,
    "startedAt": TS-3000, "totalTokens": 2345, "totalTokensFresh": True,
    "contextTokens": 32000,
}


def data(*rows, stamp=TS):
    return {"ts": stamp, "hasMore": False, "nextOffset": None, "sessions": rows,
            "count": len(rows), "totalCount": len(rows)}


def row(n, **other):
    return {**SOURCE, "key": f"agent:main:session:{n}", **other}


class Feed(unittest.TestCase):
    def test_live_request_and_default_privacy(self):
        with patch.object(h, "gateway", return_value=data(row(1))) as request, \
                patch.object(h.time, "time_ns", return_value=TS*1_000_000):
            wire = h.Roster().read()
        request.assert_called_once_with("sessions.list", {
            "activeOnly": True, "limit": 200, "rowMode": "compact",
            "includeLastMessage": False, "includeDerivedTitles": False})
        self.assertEqual(wire, f"HS1|{TS}|1|0|0;1|MAIN||2345|32000|3")
        self.assertNotIn("secret", wire.lower())

    def test_alias_and_opt_in_label_never_use_messages(self):
        r = h.Roster({"main": "Auggie"}, labels=True)
        wire = r.project(data(row(1), row(2,label=None)))
        self.assertIn("1|AUGGIE|TRAIN CAFE / TEST DE|", wire)
        self.assertIn("2|AUGGIE||", wire)
        self.assertNotIn("secret",wire.lower())
        self.assertEqual(wire.count(";"),2)
        wire = h.Roster().project(data(row(1, agentId="private@example.com")))
        self.assertIn("|AGENT||", wire)

    def test_token_freshness_unknown_and_zero_are_not_the_same(self):
        work = [row(1,totalTokens=0),row(2,totalTokensFresh=False),
                row(3,totalTokens=True,contextTokens=0),row(4,totalTokensFresh=None),
                row(5,startedAt=TS+1,contextTokens=None)]
        wire = h.Roster().project(data(*work))
        for expected in ["1|MAIN||0|32000|3","2|MAIN||-|32000|3","3|MAIN||-|-|3",
                         "4|MAIN||-|32000|3","5|MAIN||2345|-|-"]:
            self.assertIn(expected,wire)

    def test_titles_prefer_renames_then_control_ui_names(self):
        auto = row(2, label=None, kind="direct", key="agent:main:dashboard:abc",
                   displayName="Check the wiring", titlePending=False)
        named = row(1, label="Claw Buoy Harbour Shift")
        self.assertEqual(h.Roster({"main": "Auggie"}, titles=True).project(data(named, auto)),
                         f"HS1|{TS}|2|0|0;1|AUGGIE|CLAW BUOY HARBOUR...|2345|32000|3;"
                         "2|AUGGIE|CHECK THE WIRING|2345|32000|3")
        for settings in ({}, {"labels": True}):
            self.assertNotIn("WIRING", h.Roster(**settings).project(data(auto)))
        self.assertEqual(h.thread_title(row(1, label="A" * 20)), "A" * 20)
        self.assertEqual(h.thread_title(row(1, label="B" * 21)), "B" * 17 + "...")
        self.assertEqual(h.thread_title(row(1, label="Review café; test|A")), "REVIEW CAFE TEST A")

    def test_titles_never_use_a_contact_message_or_identifier_as_fallback(self):
        control = row(1, label=None, kind="direct", key="agent:main:dashboard:abc",
                      derivedTitle="private text", displayName="Private contact")
        for changes in ({"key": "agent:main:direct:abc"}, {"channel": "whatsapp"},
                        {"titlePending": True}, {"displayName": None}, {"kind": "group"},
                        {"label": "private@example.com"}, {"label": "session-id"},
                        {"displayName": "agent:main:dashboard:abc"}, {"label": "+1 (555) 123-4567"},
                        {"label": "https://example.com"}, {"label": " " , "displayName": ""}):
            with self.subTest(changes=changes):
                wire = h.Roster(titles=True).project(data({**control, **changes}))
                self.assertEqual(wire, f"HS1|{TS}|1|0|0;1|MAIN||2345|32000|3")

    def test_threads_not_agent_counts_and_sort_stable_across_updates(self):
        q = row(1,status="queued")
        a = row(2)
        b = row(3)
        r = h.Roster()
        wire = r.project(data(q,a,b))
        self.assertIn("|2|1|0;2|MAIN||2345|32000|3;3|MAIN||2345|32000|3;1|MAIN||2345|32000|-",wire)
        self.assertEqual(r.project(data(b,q,a)),wire)
        self.assertEqual(r.project(data()), f"HS1|{TS}|0|0|0")
        self.assertFalse(r.ids)

    def test_overflow_pages_and_heap_bound(self):
        rows = [row(n,agentId="EXAMPLENME",label="A"*20,totalTokens=999999999,
                    contextTokens=999999999,startedAt=1_700_000_000_000) for n in range(200)]
        r = h.Roster(labels=True)
        found = []
        for page in range(34):
            wire = r.project(data(*rows, stamp=TS+page*h.PAGE_MS))
            head,*entries = wire.split(";")
            self.assertTrue(head.endswith(f"|200|0|{page*6}"))
            self.assertLessEqual(len(wire),512)
            found += [int(e.partition("|")[0]) for e in entries]
        self.assertEqual(found,list(range(1,201)))
        self.assertIn("|200|0|0;",r.project(data(*rows,stamp=TS+34*h.PAGE_MS)))
        self.assertIn("|1|0|0;",r.project(data(rows[0],stamp=TS+35*h.PAGE_MS)))

    def test_no_false_idle_or_phantom_workers(self):
        bad = [data(row(1,hasActiveRun=False)),data(row(1,status="done")),
               data(row(1),row(1)),data(row(1,key=None)),data({}),data("bad"),{},
               {**data(),"hasMore":True},{**data(),"truncationReason":"scan"},
               {**data(),"nextOffset":200},{**data(),"totalCount":1},
               {**data(),"count":200},{**data(),"ts":0},data(*(row(i) for i in range(201)))]
        for d in bad:
            with self.assertRaises(h.FeedError):
                h.Roster().project(d)
        for stamp in (TS-45000,TS+5001):
            with patch.object(h, "gateway", return_value=data(stamp=stamp)), \
                    patch.object(h.time, "time_ns", return_value=TS*1_000_000), \
                    self.assertRaises(h.FeedError):
                h.Roster().read()

    def test_gateway_errors_do_not_dump_private_data(self):
        for error in (subprocess.TimeoutExpired("private",11), FileNotFoundError("private"),
                      subprocess.CalledProcessError(1, "private")):
            with patch.object(h.subprocess, "run", side_effect=error), self.assertRaises(h.FeedError) as err:
                h.gateway("sessions.list", {})
            self.assertNotIn("private", str(err.exception))
        with patch.object(h.subprocess, "run", return_value=subprocess.CompletedProcess([],0,b"private")), \
                self.assertRaises(h.FeedError):
            h.gateway("sessions.list",{})

    def test_only_matching_firmware_and_typed_ack(self):
        wire = h.Roster().project(data(row(1)))
        def rpc(method,params):
            self.assertEqual(method,"node.invoke")
            self.assertEqual(params["nodeId"],NODE)
            command=params["command"]
            reply={"ok":True, "command":command, "nodeId":NODE}
            if command=="display.state":
                self.assertEqual(params["params"], {"harbour":True})
                return {**reply, "payload":{"firmwareRelease":"claw-buoy-harbour-shift-v1","harbourVersion":1}}
            self.assertEqual(command,"display.update")
            self.assertEqual(params["params"],{"harbour":wire})
            return {**reply, "payloadJSON":json.dumps({"updated":True,"harbourVersion":1,"stampMs":TS})}
        with patch.object(h,"gateway",side_effect=rpc) as cli:
            h.verify_node(NODE)
            h.send(NODE,wire)
            self.assertEqual(cli.call_count,2)
        with patch.object(h,"invoke",return_value={"firmwareRelease":"old"}), self.assertRaises(h.FeedError):
            h.verify_node(NODE)
        with patch.object(h,"invoke",return_value={"updated":True, "harbourVersion":1,"stampMs":TS-1}), \
                self.assertRaises(h.FeedError):
            h.send(NODE,wire)
        with patch.object(h,"gateway",return_value={"ok":True,"nodeId":"wrong-node","command":"display.update"}), \
                self.assertRaises(h.FeedError):
            h.send(NODE,wire)


class Publisher(unittest.TestCase):
    """Exercise the actual --node loop with an offline CLI and a virtual clock."""

    def run_feed(self, replies, ticks):
        calls, sleeps = [], []
        replies = iter(replies)

        def cli(argv, **kwargs):
            method, params = argv[3], json.loads(argv[-1])
            calls.append((method, params))
            answer = next(replies)
            if isinstance(answer, Exception):
                raise answer
            if method == "node.invoke":
                self.assertEqual(params["nodeId"], NODE)
                answer = {"ok": True, "nodeId": NODE, "command": params["command"], "payload": answer}
            return subprocess.CompletedProcess(argv, 0, json.dumps(answer).encode())

        def wait(seconds):
            sleeps.append(seconds)
            if len(sleeps) >= ticks:
                raise KeyboardInterrupt()

        out = io.StringIO()
        with patch.object(h.subprocess, "run", side_effect=cli), \
                patch.object(h.time, "sleep", side_effect=wait), \
                patch.object(h.time, "monotonic", return_value=0), \
                patch.object(h.time, "time_ns", return_value=(TS+24000)*1_000_000), \
                patch.object(sys, "argv", ["harbour.py", "--node", NODE, "--alias", "main=Auggie"]), \
                patch.object(sys, "stdout", out), patch.object(sys, "stderr", out):
            result = h.main()
        self.assertNotIn("private", out.getvalue())
        return result, calls, sleeps

    state = {"firmwareRelease": "claw-buoy-harbour-shift-v1", "harbourVersion": 1}
    offline = subprocess.CalledProcessError(1, "private", stderr=b"Gateway call failed: Error: node not connected")

    def test_board_reconnect_rechecks_firmware_and_never_replays(self):
        result, calls, sleeps = self.run_feed([
            self.state, data(row(1)), {"updated": True, "harbourVersion": 1, "stampMs": TS},
            data(row(1), stamp=TS+12000), self.offline,
            self.offline,
            self.state, data(stamp=TS+24000),
            {"updated": True, "harbourVersion": 1, "stampMs": TS+24000},
        ], 4)
        self.assertEqual(result, 0)
        self.assertEqual([p.get("command", m) for m, p in calls], [
            "display.state", "sessions.list", "display.update",
            "sessions.list", "display.update", "display.state",
            "display.state", "sessions.list", "display.update",
        ])
        self.assertEqual(calls[-1][1]["params"], {"harbour": f"HS1|{TS+24000}|0|0|0"})
        self.assertEqual(sleeps[0], h.POLL)
        self.assertTrue(0 < sleeps[1] < sleeps[2] <= 30)
        self.assertEqual(sleeps[3], h.POLL)

    def test_long_outage_caps_wait_and_success_resets_it(self):
        unavailable = subprocess.CalledProcessError(
            1, "private", output=b'{"error":{"message":"Gateway closed (1006 abnormal closure)"}}')
        ack = {"updated": True, "harbourVersion": 1, "stampMs": TS}
        result, calls, sleeps = self.run_feed([
            *([unavailable] * 7), self.state, data(row(1)), ack,
            subprocess.TimeoutExpired("private", 11),
        ], 9)
        self.assertEqual(result, 0)
        self.assertEqual(sleeps, [3, 6, 12, 24, 30, 30, 30, h.POLL, 3])
        self.assertEqual(sum(p.get("command") == "display.update" for _, p in calls), 1)
        self.assertEqual(calls[-1][0], "sessions.list")

    def test_structured_gateway_diagnostics(self):
        for error, expected in [
            ({"type":"gateway_request_error", "code":"UNAVAILABLE",
              "details":{"nodeError":{"code":"NOT_CONNECTED"}}}, True),
            ({"type":"gateway_request_error", "code":"UNAVAILABLE",
              "details":{"code":"ROUTE_CHANGED"}}, True),
            ({"type":"gateway_transport_error", "kind":"timeout"}, True),
            ({"type":"gateway_transport_error", "kind":"closed", "code":1012}, True),
            ({"type":"gateway_transport_error", "kind":"closed", "code":1008}, False),
            ({"type":"gateway_request_error", "code":"FORBIDDEN", "message":"node disconnected"}, False),
            ({"type":"gateway_credentials_required", "message":"gateway not reachable"}, False),
        ]:
            failure = subprocess.CalledProcessError(1, "private", output=json.dumps({"error":error}).encode())
            with self.subTest(error=error), patch.object(h.subprocess, "run", side_effect=failure):
                with self.assertRaises(h.FeedError) as caught:
                    h.gateway("node.invoke", {})
                self.assertEqual(isinstance(caught.exception, h.LinkError), expected)

    def test_lost_ack_times_out_without_reusing_the_old_sample(self):
        for diagnostic in [b"DISCONNECTED: node disconnected (display.update)",
                           b"TIMEOUT: node invoke timed out",
                           b"node connection changed before dispatch"]:
            with self.subTest(diagnostic=diagnostic):
                result, calls, sleeps = self.run_feed([
                    self.state, data(row(1)), subprocess.CalledProcessError(1, "private", stderr=diagnostic),
                    self.state, data(row(2), stamp=TS+24000),
                    {"updated": True, "harbourVersion": 1, "stampMs": TS+24000},
                ], 2)
                self.assertEqual(result, 0)
                self.assertEqual(sleeps, [3, h.POLL])
                self.assertEqual(calls[3][1]["command"], "display.state")
                self.assertTrue(calls[5][1]["params"]["harbour"].startswith(f"HS1|{TS+24000}|1|0|0;"))

    def test_wrong_firmware_after_outage_never_gets_an_update(self):
        result, calls, sleeps = self.run_feed([
            self.offline, {"harbourVersion": 1, "firmwareRelease": "old"},
        ], 2)
        self.assertEqual(result, 1)
        self.assertEqual(sleeps, [3])
        self.assertEqual([p["command"] for _, p in calls], ["display.state", "display.state"])

    def test_permanent_errors_and_invalid_data_stop_without_backoff(self):
        for replies in [
            [subprocess.CalledProcessError(1, "private", stderr=b"permission denied: node not connected")],
            [subprocess.CalledProcessError(1, "private", stderr=b"unknown command")],
            [self.state, {**data(), "hasMore": True}],
            [self.state, data(), {"updated": True, "harbourVersion": 1, "stampMs": TS-1000}],
        ]:
            with self.subTest(replies=replies):
                result, calls, sleeps = self.run_feed(replies, 1)
                self.assertEqual(result, 1)
                self.assertEqual(sleeps, [])
                self.assertEqual(len(calls), len(replies))


if __name__ == "__main__":
    unittest.main()
