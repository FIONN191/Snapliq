import base64,json,os,plistlib,sys
from pathlib import Path
from urllib.parse import urlsplit
brand=json.loads(Path("brand/product.json").read_text())
identity=json.loads(Path("config/development.json").read_text())
chrome=json.loads(Path("config/chrome-development.json").read_text())
info={"SnapliqChromeExtensionID":chrome["extensionId"],"CFBundleName":brand["desktopName"],"CFBundleDisplayName":brand["desktopName"],"CFBundleIdentifier":identity["macBundleIdentifier"],"CFBundleExecutable":"Snapliq","CFBundlePackageType":"APPL","CFBundleShortVersionString":brand["version"],"CFBundleVersion":"10","NSMicrophoneUsageDescription":"Snapliq uses the microphone only when you enable microphone recording.","SnapliqDataDirectory":identity["dataDirectory"],"LSMinimumSystemVersion":"14.0","LSUIElement":True,"NSHighResolutionCapable":True,"CFBundleIconFile":"AppIcon","SnapliqTagline":brand["tagline"],"NSPrincipalClass":"NSApplication"}
if os.environ.get("SNAPLIQ_SPARKLE_DIST"):
    feed=os.environ["SNAPLIQ_UPDATE_FEED_URL"]
    key=os.environ["SNAPLIQ_UPDATE_PUBLIC_KEY"]
    location=urlsplit(feed)
    if location.scheme!="https" or not location.hostname or location.username or location.password or location.fragment:
        raise SystemExit("Sparkle requires a public HTTPS appcast URL")
    if len(base64.b64decode(key,validate=True))!=32:
        raise SystemExit("Sparkle requires a 32-byte Ed25519 public key in Base64")
    info.update(SUFeedURL=feed,SUPublicEDKey=key,SUVerifyUpdateBeforeExtraction=True,
                SURequireSignedFeed=True,SUSignedFeedFailureExpirationInterval=0,
                SUEnableAutomaticChecks=True,SUAutomaticallyUpdate=False,
                SUScheduledCheckInterval=21600)
(Path(sys.argv[1] if len(sys.argv)>1 else "outputs/candidate/Snapliq.app")/"Contents/Info.plist").write_bytes(plistlib.dumps(info))
