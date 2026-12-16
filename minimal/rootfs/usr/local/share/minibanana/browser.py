# SPDX-License-Identifier: MIT
"""Small, read-only HTTPS text renderer; invoked once per page as nobody."""
import html.parser
import resource
import signal
import ssl
import sys
import urllib.error
import urllib.parse
import urllib.request

MAX_BODY = 256 * 1024
MAX_TEXT = 16 * 1024
MAX_LINKS = 16
MAX_URL = 511


def https_url(value):
  if not 8 < len(value) <= MAX_URL or any(not 33 <= ord(c) <= 126 for c in value):
    raise ValueError('Invalid HTTPS address')
  url = urllib.parse.urlsplit(value)
  if url.scheme != 'https' or not url.hostname or url.username is not None or url.password is not None:
    raise ValueError('Only HTTPS addresses without credentials are supported')
  # Validate malformed port numbers before handing a URL to the transport.
  _ = url.port
  return urllib.parse.urlunsplit(url._replace(fragment=''))


class HTTPSRedirect(urllib.request.HTTPRedirectHandler):
  max_redirections = 5
  max_repeats = 2

  def redirect_request(self, req, fp, code, msg, headers, newurl):
    return super().redirect_request(req, fp, code, msg, headers, https_url(newurl))


def clean(value):
  return ''.join(c if 32 <= ord(c) <= 126 else ' ' for c in value)


class TextPage(html.parser.HTMLParser):
  blocked = {'script', 'style', 'template', 'noscript', 'svg', 'iframe', 'object', 'head'}
  breaks = {'p', 'div', 'li', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'br', 'tr', 'section', 'article', 'blockquote', 'pre'}

  def __init__(self, url):
    super().__init__(convert_charrefs=True)
    self.url = url
    self.hidden = []
    self.parts = []
    self.length = 0
    self.links = []
    self.anchor = None

  def append(self, value):
    if self.length >= MAX_TEXT:
      return
    value = value[:MAX_TEXT-self.length]
    self.parts.append(value)
    self.length += len(value)

  def handle_starttag(self, tag, attrs):
    if tag in self.blocked:
      self.hidden.append(tag)
    if self.hidden:
      return
    if tag in self.breaks:
      self.append('\n')
    if tag == 'a' and len(self.links) < MAX_LINKS:
      href = dict(attrs).get('href')
      try:
        self.anchor = [https_url(urllib.parse.urljoin(self.url, href)), ''] if href else None
      except (ValueError, TypeError):
        self.anchor = None

  def handle_endtag(self, tag):
    if self.hidden:
      if tag == self.hidden[-1]:
        self.hidden.pop()
      return
    if tag == 'a' and self.anchor is not None:
      if len(self.links) < MAX_LINKS:
        self.links.append(tuple(self.anchor))
        self.append(' [%d] ' % len(self.links))
      self.anchor = None
    if tag in self.breaks:
      self.append('\n')

  def handle_data(self, data):
    if self.hidden:
      return
    text = ' '.join(clean(data).split())
    if text:
      self.append(text + ' ')
      if self.anchor is not None:
        self.anchor[1] = (self.anchor[1] + ' ' + text).strip()[:80]

  def output(self):
    for url, label in self.links:
      print('LINK ' + url + '\t' + label)
    print('PAGE')
    print(self.url + '\n')
    text = '\n'.join(' '.join(line.split()) for line in ''.join(self.parts).splitlines())
    print(text.strip() or '(No readable text)')


def fetch(url):
  context = ssl.create_default_context(cafile='/etc/ssl/certs/ca-certificates.crt')
  opener = urllib.request.build_opener(urllib.request.ProxyHandler({}),
                                       HTTPSRedirect(), urllib.request.HTTPSHandler(context=context))
  request = urllib.request.Request(https_url(url), headers={'User-Agent': 'MiniBanana-Text/1', 'Accept': 'text/html,text/plain'})
  with opener.open(request, timeout=8) as response:
    final_url = https_url(response.geturl())
    kind = response.headers.get_content_type()
    if kind not in ('text/html', 'application/xhtml+xml', 'text/plain'):
      raise ValueError('Unsupported content type')
    body = response.read(MAX_BODY + 1)
    if len(body) > MAX_BODY:
      raise ValueError('Page exceeds 256 KiB limit')
    charset = response.headers.get_content_charset() or 'utf-8'
    # Decode only a small set of ordinary web encodings, never arbitrary codecs.
    if charset.lower() not in ('utf-8', 'utf8', 'ascii', 'us-ascii', 'iso-8859-1', 'latin-1', 'windows-1252'):
      charset = 'utf-8'
    text = body.decode(charset, errors='replace')
    if kind == 'text/plain':
      print('PAGE')
      print(final_url + '\n')
      print('\n'.join(clean(line) for line in text[:MAX_TEXT].splitlines()))
    else:
      page = TextPage(final_url)
      page.feed(text)
      page.close()
      page.output()


if __name__ == '__main__':
  # No persistent profile or cookies; bound CPU, memory, output and wall time.
  signal.alarm(20)
  resource.setrlimit(resource.RLIMIT_AS, (96 * 1024 * 1024, 96 * 1024 * 1024))
  resource.setrlimit(resource.RLIMIT_CPU, (10, 10))
  try:
    if len(sys.argv) != 2:
      raise ValueError('Expected one HTTPS address')
    fetch(sys.argv[1])
  except (OSError, ValueError, urllib.error.URLError, MemoryError, RecursionError) as error:
    print('Unable to load page. ' + clean(str(error))[:200])
    print('Check Wi-Fi and device date/time. Certificates are verified.')
    sys.exit(1)
