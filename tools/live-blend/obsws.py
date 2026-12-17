import asyncio, json, base64, uuid, io
import os
import websockets
PORT = int(os.environ.get("OBS_WS_PORT", "4455"))
class OBS:
    async def __aenter__(self):
        self.ws = await websockets.connect("ws://127.0.0.1:%d" % PORT, max_size=None)
        await self.ws.recv()
        await self.ws.send(json.dumps({"op":1,"d":{"rpcVersion":1}}))
        await self.ws.recv()
        return self
    async def __aexit__(self,*a):
        await self.ws.close()
    async def req(self, t, d=None):
        rid=str(uuid.uuid4())
        await self.ws.send(json.dumps({"op":6,"d":{"requestType":t,"requestId":rid,"requestData":d or {}}}))
        while True:
            m=json.loads(await self.ws.recv())
            if m["op"]==7 and m["d"]["requestId"]==rid:
                r=m["d"]
                if not r["requestStatus"]["result"]:
                    raise RuntimeError(f"{t}: {r['requestStatus']}")
                return r.get("responseData",{})
    async def shot(self, name, w=None, h=None):
        d={"sourceName":name,"imageFormat":"png"}
        if w: d.update(imageWidth=w,imageHeight=h)
        r=await self.req("GetSourceScreenshot",d)
        from PIL import Image
        return Image.open(io.BytesIO(base64.b64decode(r["imageData"].split(",",1)[1]))).convert("RGBA")
