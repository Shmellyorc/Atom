"""Generate search and sharing metadata from the rendered documentation."""

from html import escape
from html.parser import HTMLParser
import json
import re
from urllib.parse import urljoin, urlsplit
from xml.etree import ElementTree as XML

SITEMAP_NAMESPACE = "http://www.sitemaps.org/schemas/sitemap/0.9"
SITE_NAME = "Atom Programming Language"
SOCIAL_IMAGE = "assets/print-shop-home.png"
SEO_START = "<!-- Atom search metadata -->"
SEO_END = "<!-- End Atom search metadata -->"
SEO_BLOCK = re.compile(rf"  {SEO_START}\n.*?  {SEO_END}\n", flags=re.S)


class HeadMetadata(HTMLParser):
    def __init__(self, head):
        super().__init__()
        self.title = ""
        self.description = ""
        self.in_title = False
        self.feed(head)

    def handle_starttag(self, tag, attrs):
        if tag == "title":
            self.in_title = True
        elif tag == "meta":
            attributes = dict(attrs)
            if attributes.get("name") == "description":
                self.description = attributes.get("content", "")

    def handle_endtag(self, tag):
        if tag == "title":
            self.in_title = False

    def handle_data(self, data):
        if self.in_title:
            self.title += data


def base_url(url):
    parts = urlsplit(url)
    if parts.scheme != "https" or not parts.hostname or parts.username or parts.password or parts.query or parts.fragment:
        raise ValueError("Use a public HTTPS base URL without credentials, a query or a fragment.")
    return url.rstrip("/") + "/"


def canonical_url(base, path):
    route = path.removesuffix("index.html") if path.split("/")[-1] == "index.html" else path
    return urljoin(base, route)


def render_metadata(head, canonical, image):
    if not canonical:
        return ['<meta name="robots" content="noindex">']
    page = HeadMetadata(head)
    if not page.title or not page.description:
        raise ValueError(f"Missing title or description for {canonical}")
    properties = {
        "og:type": "website",
        "og:site_name": SITE_NAME,
        "og:title": page.title,
        "og:description": page.description,
        "og:url": canonical,
        "og:image": image,
        "og:image:alt": "An illustration of contiguous point records in Atom packed storage",
    }
    tags = [f'<link rel="canonical" href="{escape(canonical, quote=True)}">']
    tags += [f'<meta property="{name}" content="{escape(value, quote=True)}">' for name, value in properties.items()]
    tags.append('<meta name="twitter:card" content="summary_large_image">')
    return tags


def add_search_metadata(site, url, paths, noindex):
    base = base_url(url)
    image = urljoin(base, SOCIAL_IMAGE)
    sitemap = XML.Element("urlset", xmlns=SITEMAP_NAMESPACE)
    for path in sorted(paths):
        file = site / path
        text = SEO_BLOCK.sub("", file.read_text(encoding="utf-8"))
        head, separator, body = text.partition("</head>")
        if not separator:
            raise ValueError(f"Missing head in {path}")
        canonical = None if path in noindex else canonical_url(base, path)
        if canonical:
            XML.SubElement(XML.SubElement(sitemap, "url"), "loc").text = canonical
        tags = render_metadata(head, canonical, image)
        if path == "index.html":
            structured = {"@context": "https://schema.org", "@type": "WebSite",
                          "name": SITE_NAME, "alternateName": "Atom", "url": canonical}
            payload = json.dumps(structured).replace("<", "\\u003c")
            tags.append(f'<script type="application/ld+json">{payload}</script>')
        block = "\n".join(f"  {line}" for line in (SEO_START, *tags, SEO_END))
        file.write_text(head + block + "\n" + separator + body, encoding="utf-8")
    XML.indent(sitemap)
    contents = XML.tostring(sitemap, encoding="utf-8", xml_declaration=True)
    (site / "sitemap.xml").write_bytes(contents + b"\n")
    (site / "robots.txt").write_text(
        f"User-agent: *\nAllow: /\n\nSitemap: {urljoin(base, 'sitemap.xml')}\n", encoding="utf-8",
    )
