source_suffix = '.rst'
master_doc = 'user'
project = 'cloonix'
version = '__LAST__'
copyright = '2006-2026, authors: Vincent Perrier and Claude.ai'
exclude_patterns = []
highlight_language = 'none'
smartquotes = False
html_theme_path = ['..']
html_theme = 'xdoc_theme'
html_title = 'User documentation'
html_permalinks = False
html_domain_indices = False
html_use_index = False
html_copy_source = False
# the demo buttons of user.rst, under doc/gen: demo_cards.py is in httpdoc
import os, sys
_here = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.dirname(_here)]
import demo_cards
demo_cards.make_user(_here)
