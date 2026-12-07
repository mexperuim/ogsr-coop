# PNG sequence -> H.264 MP4 through Blender's sequencer (no ffmpeg on this machine). args: -- frames_dir out.mp4 [crf]
import bpy, sys, os, glob
a=sys.argv[sys.argv.index('--')+1:]; src,dst=a[0],a[1]; crf=a[2] if len(a)>2 else 'MEDIUM'
files=sorted(os.path.basename(f) for f in glob.glob(os.path.join(src,'f_*.png')))
sc=bpy.context.scene; sc.sequence_editor_create()
ed=sc.sequence_editor; coll=ed.strips if hasattr(ed,'strips') else ed.sequences
s=coll.new_image("v",os.path.join(src,files[0]),1,1)
for f in files[1:]: s.elements.append(f)
sc.frame_start=1; sc.frame_end=len(files)
sc.render.fps=30; sc.render.resolution_x=1280; sc.render.resolution_y=720; sc.render.resolution_percentage=100
r=sc.render
if hasattr(r.image_settings,'media_type'): r.image_settings.media_type='VIDEO'
r.image_settings.file_format='FFMPEG'
r.ffmpeg.format='MPEG4'; r.ffmpeg.codec='H264'; r.ffmpeg.constant_rate_factor=crf; r.ffmpeg.ffmpeg_preset='GOOD'; r.ffmpeg.audio_codec='NONE'
r.filepath=dst; r.use_file_extension=False
bpy.ops.render.render(animation=True)
print("MP4",dst,os.path.getsize(dst))
