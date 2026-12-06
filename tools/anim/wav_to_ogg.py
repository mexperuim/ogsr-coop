# WAV -> OGG Vorbis through Blender's audio library (no ffmpeg on this machine). args: -- in.wav out.ogg
import aud, sys
a=sys.argv[sys.argv.index('--')+1:]; src,dst=a[0],a[1]
s=aud.Sound.file(src)
print("SPECS",s.specs,s.length)
s.write(dst, rate=44100, channels=aud.CHANNELS_STEREO, format=aud.FORMAT_S16, container=aud.CONTAINER_OGG, codec=aud.CODEC_VORBIS, bitrate=128000)
print("WROTE",dst)
