#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Regenerates tests/fixtures/expected.json by running core-python itself.

Every byte the C suite compares against comes from here, so the parity claim is
checkable rather than asserted: the inputs live in this file and the outputs are
whatever the normative implementation returned.

    python3 tests/tools/generateExpected.py            # write the fixture
    python3 tests/tools/generateExpected.py --check     # exit 1 on any diff

core-python and ecdsa-python are imported, never installed: point PYTHONPATH at
a checkout of each, or pip-install starkcore and starkbank-ecdsa at the versions
the "_generator" key of the current fixture records.

sort_keys and indent are fixed so the file is byte-stable across runs, and the
"_generator" key stamps the two package versions plus the interpreter, which is
what lets a reviewer tell which implementation produced a given byte.

One value is deliberately NOT regenerated. ecdsa-python's RFC 6979 is hedged:
it mixes fresh entropy into K-init, so the same key and message yield a
different signature every run (ellipticcurve/utils/integer.py). Minting one here
would make the fixture differ from itself on every invocation and the CI
regenerate-and-diff job could never pass, so an existing auth.signature is kept
whenever it still verifies against the fixture public key, and a new one is
minted only when it is missing or no longer valid.
"""

import json
import os
import re
import sys

from starkcore import version as corePythonVersion
from starkcore.user.__project import Project
from starkcore.user.__organization import Organization
from starkcore.user.__marketplaceapp import MarketplaceApp
from starkcore.utils import rest
from starkcore.utils.api import cast_json_to_api_format, endpoint, last_name, last_name_plural
from starkcore.utils.case import camel_to_kebab, camel_to_snake, snake_to_camel
from starkcore.utils.host import StarkHost
from starkcore.utils.resource import Resource
from starkcore.utils.url import urlencode

from ellipticcurve import Ecdsa, PrivateKey, PublicKey, Signature

INDENT = 1
FIXTURE = "expected.json"

CAMEL_NAMES = [
    "workspaceId", "boletoV2", "BoletoLog", "taxID", "id", "ID",
    "transferV2Log", "a1B2", "alreadysnake", "HTTPServer", "xY",
]

SNAKE_NAMES = [
    "tax_id", "tax_ID", "workspace_id", "id", "a_b_c", "credit_holder",
    "_leading", "double__under", "trailing_", "a_b2c",
]

RESOURCE_NAMES = [
    "Boleto", "BoletoLog", "BoletoHolmes", "BoletoHolmesLog", "Invoice",
    "InvoicePullRequest", "Transfer", "TransferLog", "EventAttempt", "Event",
    "DictKey", "PaymentPreview", "IssuingHolder", "CorporateCard", "Workspace",
    "Balance", "Entity", "Category", "Key", "Country", "Boy", "Day", "Journey",
]

# The last four straddle 1e15 and 2^53, the boundary where starkcoreIsIntegral
# used to cut over to float formatting and turn an id into "5656565656565656.0"
# (L4/I1).
#
# Two input classes are deliberately absent, because no fix could make C match
# them: an integer above 2^53 and an integral float such as 0.0 or 1e15. Python's
# json keeps int and float apart by the token's spelling, while this library
# carries every query number as one C double - starkcore.h says so, and promises
# exactness only below 2^53. str(0.0) is "0.0" and str(0) is "0" from the same
# double, so the distinction is gone before url_encode ever sees it.
URL_QUERIES = [
    {},
    {"limit": 10},
    {"limit": None, "cursor": None},
    {"after": "2020-04-01", "before": "2020-04-30"},
    {"tags": ["john", "smith"], "ids": ["1", "2", "3"]},
    {"expand": ["rules", "credit_holder"], "limit": 100},
    {"is_delivered": True, "is_valid": False},
    {"amount": 0, "name": "a b&c=d/e?f~x.y-z_w", "tax_id": "012.345.678-90"},
    {"limit": 1},
    {"cursor": "abc==", "status": ["created", "paid"]},
    {"nested": [["a", "b"], "c"], "utf": u"ção"},
    {"id": 999999999999999, "next": 1000000000000000, "over": 1000000000000001},
    {"id": 5656565656565656, "exact": 9007199254740992, "negint": -5656565656565656},
    {"rate": 1.5, "tiny": 1e-07, "huge": 1e21, "small": 0.075},
    {"neg": -2.25, "point": 0.1, "cents": 100},
]

CAST_INPUTS = [
    {
        "tax_id": "012",
        "amount": 100,
        "none_field": None,
        "nested": {
            "due_date": "2020-01-01",
            "inner_none": None,
            "list": [{"a_b": 1, "c": None}, None, 2],
        },
        "flag": False,
        "zero": 0,
        "empty_str": "",
    },
    {"already": "x", "Camel_Case": 1},
]

# json.loads/dumps(sort_keys=True) is the second chance parse.py:83 gives a
# signature, so these are the documents the C normalizer has to match byte for
# byte. The last four are the classes the suite used to have no case for:
# U+007F through U+009F, a NUL inside a key, duplicate keys, and non-ASCII.
NORMALIZED_INPUTS = [
    u'{"event": {"id": "1", "log": {"type": "created"}}, "b": 2}',
    u'{"z":1,"a":[3,2,{"y":null,"x":true}],"m":false,"s":"ção","f":1.5,'
    u'"i":-7,"e":1e21,"big":12345678901234567890,"g":100.0,"h":1e-7,"k":0.1,'
    u'"t":"tab\\tq\\"b\\\\s/"}',
    u'[{"b":1,"a":2},"x",1e15,1e16,-0.0,123456789012345680000]',
    u'{"del":"\\u007f","pad":"\\u0080","apc":"\\u009f","nel":"\\u0085",'
    u'"span":"\\u007f\\u0080\\u008f\\u009f~ "}',
    u'{"a":1,"a":2}',
    u'{"b":1,"b":2,"a":3,"b":4}',
    u'{"k\\u0000a":1,"k\\u0000b":2,"k":3,"v":"\\u0000mid"}',
    u'{"amount":1.5,"rate":0.075,"cents":100,"neg":-2.25e-3,"exp":1.0e2}',
]

PYTHON_DUMPS_PAYLOAD = {"amount": 100, "name": "Jon", "tags": ["a", "b"], "nested": {"x": 1.5}}
SIGNED_BODY_PAYLOAD = {"amount": 100, "name": "Jon"}

CURVE_FIXTURES = [
    ("prime256v1", "p256PrivateKey.pem", "p256PublicKey.pem"),
    ("secp384r1", "p384PrivateKey.pem", "p384PublicKey.pem"),
]
CURVE_MESSAGE = '{"event": {"id": "42"}}'

ACCESS_TIME = "1700000000.123456"
PROJECT_ID = "5656565656565656"


class Transfer(Resource):

    def __init__(self, id=None):
        Resource.__init__(self, id=id)


# rest.get_stream's loop is the spec stream.c mirrors; driving it with canned
# pages is the only way to learn what python actually requests, including that
# an empty cursor ends the stream because "" is falsy (H5).
PAGINATION_TRANSCRIPTS = [
    {
        "name": "cursor chain then absent",
        "limit": None,
        "pages": [
            u'{"transfers": [{"id": "1"}, {"id": "2"}], "cursor": "c1"}',
            u'{"transfers": [{"id": "3"}], "cursor": "c2"}',
            u'{"transfers": [{"id": "4"}]}',
        ],
    },
    {
        "name": "empty cursor ends the stream",
        "limit": None,
        "pages": [
            u'{"transfers": [{"id": "1"}], "cursor": "c1"}',
            u'{"transfers": [{"id": "2"}], "cursor": ""}',
            u'{"transfers": [{"id": "never"}], "cursor": ""}',
        ],
    },
    {
        "name": "empty cursor on the first page",
        "limit": None,
        "pages": [u'{"transfers": [{"id": "1"}], "cursor": ""}'],
    },
    {
        "name": "empty page with an empty cursor",
        "limit": None,
        "pages": [u'{"transfers": [], "cursor": ""}'],
    },
    {
        "name": "null cursor ends the stream",
        "limit": None,
        "pages": [u'{"transfers": [{"id": "1"}], "cursor": null}'],
    },
    {
        "name": "limit 150 stops on the flat minus-100 bookkeeping",
        "limit": 150,
        "pages": [
            u'{"transfers": [{"id": "1"}, {"id": "2"}], "cursor": "c1"}',
            u'{"transfers": [{"id": "3"}], "cursor": "c2"}',
            u'{"transfers": [{"id": "4"}]}',
        ],
    },
]


def readFixture(name):
    with open(os.path.join(fixtureDirectory(), name)) as handle:
        return handle.read()


def fixtureDirectory():
    return os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fixtures")


def caseSection():
    return {
        "camel_to_snake": dict((name, camel_to_snake(name)) for name in CAMEL_NAMES),
        "camel_to_kebab": dict((name, camel_to_kebab(name)) for name in CAMEL_NAMES),
        "snake_to_camel": dict((name, snake_to_camel(name)) for name in SNAKE_NAMES),
    }


def apiSection():
    resources = [{"name": name, "class": Transfer} for name in RESOURCE_NAMES]
    return {
        "endpoint": dict((r["name"], endpoint(r)) for r in resources),
        "last_name": dict((r["name"], last_name(r)) for r in resources),
        "last_name_plural": dict((r["name"], last_name_plural(r)) for r in resources),
    }


def sortedCopy(mapping):
    """A copy whose iteration order is the order the fixture will be written in.

    The fixture is rendered with sort_keys, and url_encode and api_cast both
    preserve the order they are handed, so the C side iterates sorted keys. The
    expected bytes have to come from that same order, or the fixture would pin an
    ordering no reader of it can reproduce. Python dicts are insertion-ordered,
    so rebuilding one from sorted items is enough.
    """
    if isinstance(mapping, dict):
        return dict((key, sortedCopy(mapping[key])) for key in sorted(mapping))
    if isinstance(mapping, list):
        return [sortedCopy(item) for item in mapping]
    return mapping


def urlSection():
    # urlencode mutates the dict it casts, so each query is handed over as a copy.
    return [{"query": sortedCopy(query), "encoded": urlencode(sortedCopy(query))}
            for query in URL_QUERIES]


def castSection():
    return [{"in": sortedCopy(payload), "out": cast_json_to_api_format(sortedCopy(payload))}
            for payload in CAST_INPUTS]


def accessIdsSection(pem):
    return {
        "project": Project(id=PROJECT_ID, environment="sandbox", private_key=pem).access_id(),
        "organization": Organization(id="1234", environment="sandbox", private_key=pem).access_id(),
        "organization_ws": Organization(id="1234", environment="sandbox", private_key=pem,
                                        workspace_id="9999").access_id(),
        "marketplace_app": MarketplaceApp(id="77", environment="sandbox", private_key=pem).access_id(),
        "marketplace_app_auth": MarketplaceApp(id="77", environment="sandbox", private_key=pem,
                                               authorization_id="88").access_id(),
    }


def authSection(pem):
    accessId = "project/{id}".format(id=PROJECT_ID)
    body = json.dumps(SIGNED_BODY_PAYLOAD)
    message = "{accessId}:{accessTime}:{body}".format(accessId=accessId, accessTime=ACCESS_TIME, body=body)
    signature = keepOrMintSignature(message=message, pem=pem)
    return {
        "access_id": accessId,
        "access_time": ACCESS_TIME,
        "body": body,
        "message": message,
        "signature": signature,
        "empty_body_message": "{accessId}:{accessTime}:".format(accessId=accessId, accessTime=ACCESS_TIME),
    }


def keepOrMintSignature(message, pem, existing=None, publicPem=None):
    """The committed signature if ecdsa-python still accepts it, else a fresh one.

    Hedged RFC 6979 means Ecdsa.sign is not reproducible, so re-signing on every
    run would make the fixture unstable; verifying instead proves the committed
    bytes are a genuine ecdsa-python signature over this exact message.
    """
    if existing is None:
        existing = currentFixture().get("auth", {}).get("signature")
    if publicPem is None:
        publicPem = readFixture("publicKey.pem")
    if existing:
        if Ecdsa.verify(message=message, signature=Signature.fromBase64(existing),
                        publicKey=PublicKey.fromPem(publicPem)):
            return existing
    return Ecdsa.sign(message=message, privateKey=PrivateKey.fromPem(pem)).toBase64()


def curvesSection():
    """ecdsa-python 3.0.0 signatures on the curves core-c accepts besides secp256k1.

    Ecdsa.sign picks the hash from the key's curve (SHA-256, or SHA-384 on
    secp384r1), so a signature here verifies in core-c only if core-c picks the
    same one. The keep-or-mint rule of keepOrMintSignature applies per curve.
    """
    committed = currentFixture().get("curves", {})
    section = {}
    for name, privateName, publicName in CURVE_FIXTURES:
        publicPem = readFixture(publicName)
        section[name] = {
            "hash": "sha384" if name == "secp384r1" else "sha256",
            "message": CURVE_MESSAGE,
            "signature": keepOrMintSignature(
                message=CURVE_MESSAGE,
                pem=readFixture(privateName),
                existing=committed.get(name, {}).get("signature"),
                publicPem=publicPem,
            ),
        }
    return section


def currentFixture():
    try:
        return json.loads(readFixture(FIXTURE))
    except (IOError, OSError, ValueError):
        return {}


def pythonDumpsSection():
    return {"payload": PYTHON_DUMPS_PAYLOAD, "dumps": json.dumps(PYTHON_DUMPS_PAYLOAD)}


def normalizedSection():
    # exactly parse.py:83's second chance
    return [{"content": content, "sorted": json.dumps(json.loads(content), sort_keys=True)}
            for content in NORMALIZED_INPUTS]


def paginationSection(pem):
    user = Project(id=PROJECT_ID, environment="sandbox", private_key=pem)
    resource = {"name": "Transfer", "class": Transfer}
    transcripts = []

    for transcript in PAGINATION_TRANSCRIPTS:
        requested = []
        pages = list(transcript["pages"])

        class Reply(object):

            def __init__(self, index):
                self.status_code = 200
                self.content = pages[index if index < len(pages) else len(pages) - 1].encode("utf-8")
                self.headers = {}

        def fakeGet(url, data, headers, timeout):
            requested.append(url)
            # A stream that never terminates would hang the generator, so the
            # transcript is capped well above any correct run; the recorded
            # length is what proves python stopped on its own.
            if len(requested) > 24:
                raise RuntimeError("runaway pagination")
            return Reply(len(requested) - 1)

        original = rest.get
        rest.get = fakeGet
        try:
            entities = list(rest.get_stream(
                sdk_version="2.35.0", host=StarkHost.bank, api_version="v2", user=user,
                resource=resource, language="en-US", timeout=15, limit=transcript["limit"],
            ))
        finally:
            rest.get = original

        transcripts.append({
            "name": transcript["name"],
            "limit": transcript["limit"],
            "pages": transcript["pages"],
            "requests": requested,
            "ids": [entity.id for entity in entities],
        })
    return transcripts


def generatorSection():
    return {
        "core_python_version": corePythonVersion,
        "ecdsa_python_version": ecdsaPythonVersion(),
        "python_version": "{major}.{minor}.{micro}".format(
            major=sys.version_info.major, minor=sys.version_info.minor, micro=sys.version_info.micro),
        "script": "tests/tools/generateExpected.py",
        "sort_keys": True,
        "indent": INDENT,
    }


def ecdsaPythonVersion():
    """ecdsa-python's version, the same answer from a checkout or from PyPI.

    The package exports no __version__, so an installed distribution and a
    checkout on PYTHONPATH keep the number in different places. Both are read
    here rather than one, because this value is compared byte for byte: CI
    regenerates the fixture from the pinned PyPI releases and fails on a diff,
    so a developer running the script against the sibling checkout has to get
    the identical string or the job would fail on provenance alone.
    """
    try:
        from importlib.metadata import version
        return version("starkbank-ecdsa")
    except Exception:
        pass
    setupPath = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(ellipticcurvePath()))), "setup.py")
    try:
        with open(setupPath) as handle:
            found = re.search(r'version\s*=\s*"([^"]+)"', handle.read())
        return found.group(1) if found else "unknown"
    except (IOError, OSError):
        return "unknown"


def ellipticcurvePath():
    import ellipticcurve
    return ellipticcurve.__file__


def build():
    pem = readFixture("privateKey.pem")
    return {
        "_generator": generatorSection(),
        "case": caseSection(),
        "api": apiSection(),
        "url": urlSection(),
        "cast": castSection(),
        "access_ids": accessIdsSection(pem),
        "auth": authSection(pem),
        "curves": curvesSection(),
        "python_dumps": pythonDumpsSection(),
        "normalized": normalizedSection(),
        "pagination": paginationSection(pem),
    }


def render(document):
    return json.dumps(document, sort_keys=True, indent=INDENT, ensure_ascii=True) + "\n"


def main():
    text = render(build())
    path = os.path.normpath(os.path.join(fixtureDirectory(), FIXTURE))

    if "--check" in sys.argv:
        with open(path) as handle:
            current = handle.read()
        if current == text:
            print("{path} is up to date".format(path=FIXTURE))
            return 0
        print("{path} differs from core-python output".format(path=FIXTURE))
        return 1

    with open(path, "w") as handle:
        handle.write(text)
    print("wrote {path}".format(path=path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
