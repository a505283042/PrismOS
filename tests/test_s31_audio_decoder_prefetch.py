"""Run real S31 decoder and producer over generated MP3 CBR/VBR and FLAC."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[1]

class AudioDecoderPrefetch(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc") and shutil.which("ffmpeg"),"cc and ffmpeg required")
    def test_mp3_flac_prefetch_pcm_seek_cancel(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=pathlib.Path(tmp);exe=p/"decoder"
            subprocess.run(["cc","-std=c11","-O1","-Wall","-Wextra","-Wno-unused-function",
                "-Wno-misleading-indentation","-DASTER_S31_AUDIO_PREFETCH=1","-pthread",
                *["-I"+str(ROOT/x) for x in ("common/audio","common/port","contract/include","third_party/dr_libs")],
                *[str(ROOT/x) for x in ("tests/s31_audio_decoder_prefetch_host.c",
                    "common/audio/aster_audio_decoder.c","common/audio/aster_audio_prefetch.c",
                    "common/audio/aster_audio_output.c","common/port/aster_power.c")],
                "-lm","-o",str(exe)],check=True,timeout=60)
            for name,rate,codec,opts in (
                ("cbr.mp3",44100,3,["-c:a","libmp3lame","-b:a","192k","-write_xing","0"]),
                ("vbr.mp3",44100,3,["-c:a","libmp3lame","-q:a","4"]),
                ("high.flac",96000,2,["-c:a","flac"]),
            ):
                path=p/name
                subprocess.run(["ffmpeg","-v","error","-f","lavfi","-i",
                    f"anoisesrc=color=pink:seed=41:sample_rate={rate}:duration=12",
                    "-ac","2",*opts,str(path)],check=True,timeout=20)
                subprocess.run([str(exe),str(path),str(codec)],check=True,timeout=30)
