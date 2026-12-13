#!/usr/bin/env python3
"""Usage: send_order_created.py USER AMOUNT_CENTS [MESSAGE_ID] [ORDER_ID]"""
import base64, json, sys, uuid, urllib.request

user, amount = sys.argv[1], int(sys.argv[2])
message_id = sys.argv[3] if len(sys.argv) > 3 else str(uuid.uuid4())
order_id = sys.argv[4] if len(sys.argv) > 4 else str(uuid.uuid4())

payload = json.dumps({"message_id": message_id, "order_id": order_id,
                      "user_id": user, "amount_cents": amount})
body = json.dumps({"properties": {"delivery_mode": 2},
                   "routing_key": "order.created",
                   "payload": payload, "payload_encoding": "string"}).encode()
auth = base64.b64encode(b"vyshmarket:vyshmarket").decode()
req = urllib.request.Request(
    "http://localhost:15672/api/exchanges/%2F/vyshmarket/publish", data=body,
    headers={"Content-Type": "application/json", "Authorization": "Basic " + auth})
print(urllib.request.urlopen(req).read().decode(), message_id, order_id)
