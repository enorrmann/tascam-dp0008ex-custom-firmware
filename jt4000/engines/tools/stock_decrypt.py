import struct, sys
M=0xFFFFFFFF
ror=lambda v,n:((v>>n)|(v<<(32-n)))&M
rol=lambda v,n:((v<<n)|(v>>(32-n)))&M
def expand(key):
    k,*ls=struct.unpack("<4I",key); r=[]
    for i in range(27):
        r.append(k); j=i%3
        ls[j]=((ror(ls[j],8)+k)&M)^i; k=rol(k,3)^ls[j]
    return r
def dec(key,data,iv=(0x11223344,0x55667788)):
    rks=expand(key); py,px=iv; out=bytearray()
    for y,x in struct.iter_unpack("<2I",data):
        cy,cx=y,x
        for rk in reversed(rks):
            y=ror(y^x,3); x=rol(((x^rk)-y)&M,8)
        out+=struct.pack("<2I",y^py,x^px); py,px=cy,cx
    return bytes(out)
key=bytes.fromhex("2d4d616b654c6f76654e6f745761722d")
d=open(sys.argv[1],"rb").read()
p=dec(key,d[:len(d)//8*8])
open(sys.argv[2],"wb").write(p)
print(sys.argv[2], " ".join(f"{w:08x}" for w in struct.unpack_from("<6I",p)))
