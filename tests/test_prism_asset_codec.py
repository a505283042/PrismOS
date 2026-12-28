import ctypes as C, importlib.util, random, struct, subprocess, tempfile, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location("codec",ROOT/"tools/prism_asset_codec.py");codec=importlib.util.module_from_spec(spec);spec.loader.exec_module(codec)
class Meta(C.Structure):
    _fields_=[(n,C.c_uint32) for n in ("raw","frame","count","physical")]
class Entry(C.Structure):
    _fields_=[(n,C.c_uint32) for n in ("offset","stored","raw","crc","mode","ref")]
class TestCodec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp=tempfile.TemporaryDirectory();cls.addClassCleanup(tmp.cleanup)
        p=Path(tmp.name);src=p/"codec.c";src.write_text('''
#include "prism_asset_codec.h"
bool header(const uint8_t*p,uint32_t raw,uint32_t size,pzc_meta_t*m){return pzc_header(p,raw,size,m);}
bool entry(const pzc_meta_t*m,uint32_t i,const uint8_t*p,pzc_entry_t*e){return pzc_entry(m,i,p,e);}
bool decode(unsigned mode,const uint8_t*p,size_t n,uint8_t*out,size_t raw){return pzc_decode(mode,p,n,out,raw);}
uint32_t crc(const uint8_t*p,size_t n){return pzc_crc(p,n);}
''')
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-shared","-fPIC","-I",str(ROOT/"common/theme"),str(src),"-o",str(p/"codec.so")],check=True)
        cls.lib=C.CDLL(str(p/"codec.so"))
        cls.lib.header.argtypes=[C.c_char_p,C.c_uint32,C.c_uint32,C.POINTER(Meta)];cls.lib.header.restype=C.c_bool
        cls.lib.entry.argtypes=[C.POINTER(Meta),C.c_uint32,C.c_char_p,C.POINTER(Entry)];cls.lib.entry.restype=C.c_bool
        cls.lib.decode.argtypes=[C.c_uint,C.c_char_p,C.c_size_t,C.c_void_p,C.c_size_t];cls.lib.decode.restype=C.c_bool
        cls.lib.crc.argtypes=[C.c_char_p,C.c_size_t];cls.lib.crc.restype=C.c_uint32
    def roundtrip(self,raw,frame,alpha):
        packed,stats=codec.encode(raw,frame,alpha)
        if packed==raw:return stats
        meta=Meta();self.assertTrue(self.lib.header(packed,len(raw),len(packed),C.byref(meta)))
        pages=[];modes=[]
        for i in range(meta.count):
            e=Entry();self.assertTrue(self.lib.entry(C.byref(meta),i,packed[20+i*24:44+i*24],C.byref(e)))
            out=C.create_string_buffer(e.raw);data=packed[e.offset:e.offset+e.stored]
            self.assertTrue(self.lib.decode(e.mode,data,len(data),out,e.raw))
            page=out.raw
            if e.mode==5:
                self.assertNotEqual(modes[e.ref],5);page=bytes(a^b for a,b in zip(page,pages[e.ref]))
            self.assertEqual(self.lib.crc(page,len(page)),e.crc)
            pages.append(page);modes.append(e.mode)
        self.assertEqual(b"".join(pages),raw)
        self.assertFalse(self.lib.header(packed,len(raw)+1,len(packed),C.byref(meta)))
        return stats
    def test_sparse_lz_dedup(self):
        frame=b"\0"*9000+b"\x99\x55\xff"*3000
        stats=self.roundtrip(frame*8,len(frame),True);self.assertGreater(stats.get("dedup",0),0)
    def test_delta(self):
        rng=random.Random(18);frame=bytes(rng.randrange(256) for _ in range(8190))
        next_frame=bytearray(frame);next_frame[100:102]=b"\x05\x06"
        stats=self.roundtrip(frame+next_frame+frame+next_frame,len(frame),True)
        self.assertGreater(stats.get("5",0),0)
    def test_palette(self):
        rng=random.Random(7)
        for colors in (16,128):
            frame=b"".join(struct.pack("<H",rng.randrange(colors)) for _ in range(4000))
            self.roundtrip(frame*3,len(frame),False)
    def test_partial_alpha(self):
        frame=b"\0\0\0"*1200+b"\x01\x02\x80"*1300
        self.roundtrip(frame*2,len(frame),True)
    def test_reject_bad_tokens(self):
        out=C.create_string_buffer(9)
        self.assertFalse(self.lib.decode(1,b"\x80\0\0",3,out,9))
        self.assertFalse(self.lib.decode(2,b"\xff",1,out,9))
    def test_random_fallback(self):
        rng=random.Random(9);raw=rng.randbytes(8190)
        self.assertEqual(codec.encode(raw,len(raw),True)[0],raw)
if __name__=="__main__":unittest.main()
