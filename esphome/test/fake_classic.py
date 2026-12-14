import socketserver, struct
regs = {}
def s(r, v): regs[r] = v & 0xFFFF
s(4115,533); s(4116,741); s(4117,58); s(4118,3); s(4119,310); s(4120,(0<<8)|3); s(4121,43)
tot=84939; s(4126, tot & 0xFFFF); s(4127, tot>>16)
s(4132,162); s(4133,422); s(4134,470)
s(4371,-76); s(4372,(109<<8)|(23+50)); s(4373,89); s(4377,448); s(4381,500)
for i,(a,b) in enumerate([(76,67),(83,65),(73,83),(49,67)]): s(4210+i,(a<<8)|b)
s(4275,5)
# AUX : 4165 = Aux2 Auto + WhizBang Jr (18), Aux1 Auto + SOC% Low (23) ; 4166/4172 = seuils
s(4165,(1<<14)|(18<<8)|(1<<6)|23); s(4166,30); s(4172,90)
# Pour simuler : écrire dans /tmp/fake_aux « marche 4165 [4166 4172] »
# (ex. « 1 87 25 35 » : AUX1 active, 4165 = 87, seuils 25 et 35)
import os
def dyn():
    try:
        f = open("/tmp/fake_aux").read().split()
        s(4130, 0x4000 if f[0] == "1" else 0); s(4165, int(f[1], 0))
        if len(f) >= 4:
            s(4166, int(f[2])); s(4172, int(f[3]))
    except (OSError, ValueError):
        pass
class H(socketserver.BaseRequestHandler):
    def handle(self):
        while True:
            d=self.request.recv(12)
            if len(d)<12: return
            tid,pid,ln,unit,fc,addr,cnt=struct.unpack(">HHHBBHH",d)
            dyn()
            data=b"".join(struct.pack(">H",regs.get(addr+1+i,0)) for i in range(cnt))
            pdu=bytes([fc,len(data)])+data
            self.request.sendall(struct.pack(">HHHB",tid,0,len(pdu)+1,unit)+pdu)
socketserver.TCPServer.allow_reuse_address=True
socketserver.ThreadingTCPServer(("127.0.0.1",5020),H).serve_forever()
