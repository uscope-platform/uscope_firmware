# Sphinx configuration for the uScope R5 firmware documentation.
#
# Build:  sphinx-build -b html docs build/docs
#    or:  cmake --build --preset r5 --target docs

project = "uScope R5 firmware"
author = "Filippo Savi"
copyright = "2026, Filippo Savi"

extensions = [
    "sphinx.ext.graphviz",
]

# Diagrams are drawn by Graphviz (the `dot` program must be installed)
graphviz_output_format = "svg"

exclude_patterns = ["_build"]
highlight_language = "c"
numfig = True

# Read the Docs theme when available, Sphinx's default theme otherwise
try:
    import sphinx_rtd_theme  # noqa: F401

    html_theme = "sphinx_rtd_theme"
    html_theme_options = {
        "navigation_depth": 3,
        "collapse_navigation": False,
    }
except ImportError:
    html_theme = "alabaster"

html_title = "uScope R5 firmware"
