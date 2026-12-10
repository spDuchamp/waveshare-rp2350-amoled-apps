# Turns the simulator's frames into docs/screenshots/.
import glob, os
from PIL import Image, ImageDraw
D = '../../docs/screenshots'
os.makedirs(D + '/apps', exist_ok=True)
for p in glob.glob('out/*.ppm'):
    Image.open(p).convert('RGB').save('%s/apps/%s.png' % (D, os.path.basename(p)[:-4]), optimize=True)
def rounded(im, r=40):
    m = Image.new('L', im.size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, im.width - 1, im.height - 1), r, fill=255)
    out = Image.new('RGBA', im.size, (0, 0, 0, 0)); out.paste(im, (0, 0), m); return out
groups = {
    'launcher': ['launcher-home', 'launcher-scrolled', 'launcher-power', 'launcher-clock'],
    'clocks': ['alarm', 'stopwatch', 'timer-set', 'timer-run'],
    'games': ['snake', 'bird', 'maze', 'dice'],
    'music': ['tuner', 'metronome', 'recorder', 'recorder-list'],
    'tools': ['level', 'doodle', 'doodle-tools', 'gallery'],
}
G = 24
for g, names in groups.items():
    c = Image.new('RGBA', (len(names) * (368 + G) + G, 448 + 2 * G), (0, 0, 0, 0))
    for i, n in enumerate(names):
        c.alpha_composite(rounded(Image.open('%s/apps/%s.png' % (D, n)).convert('RGB')), (G + i * (368 + G), G))
    c.save('%s/%s.png' % (D, g), optimize=True)
