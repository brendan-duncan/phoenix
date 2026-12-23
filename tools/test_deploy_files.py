"""Exercise deployment manifests without connecting to a server."""

import io
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

import deploy_analytics
import deploy_cloud
import deploy_files
import deploy_site
from web import deploy_web


def members(data):
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
        assert all(item.isfile() for item in archive)
        return set(archive.getnames())


class DeploymentFiles(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def make(self, *names):
        for name in names:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture", encoding="utf-8")

    @patch.object(deploy_files, "tracked_files", return_value=None)
    def test_source_tarball_without_git(self, _):
        self.make("index.html", ".nojekyll", "assets/site.js", ".env.production",
                  "tls.key", "old.db.gz", "data.sqlite3", "settings.ini", "client_secret.json",
                  "secrets.js", ".git/config", "backup/index.html", ".ssh/id_rsa", "access.log")
        with patch.object(deploy_site, "SITE", self.root):
            data = deploy_site.make_archive(list(deploy_site.site_files()), {})
        self.assertEqual(members(data), {"index.html", ".nojekyll", "assets/site.js"})

    def test_git_excludes_untracked_files_even_with_public_extensions(self):
        self.make("page.html", "local.html")
        with patch.object(deploy_files, "ROOT", self.root), \
                patch.object(deploy_files, "tracked_files", return_value={"page.html"}):
            self.assertEqual(list(deploy_files.source_files(self.root, deploy_files.SITE)),
                             [self.root / "page.html"])

    @patch.object(deploy_files, "tracked_files", return_value=None)
    def test_application_and_starter_manifests(self, _):
        self.make("app.mjs", "secret.mjs", "credentials.json", "lesson.json", "backup.db",
                  "picture.png", "nested/.env", "id_ed25519", "settings.ini", "copy.db.gz")
        data = deploy_cloud.archive([("resources/tutorials", self.root)], {})
        self.assertEqual(members(data), {"resources/tutorials/lesson.json", "resources/tutorials/picture.png"})
        data = deploy_cloud.archive([("cloud/lib", self.root)], {})
        self.assertEqual(members(data), {"cloud/lib/app.mjs", "cloud/lib/picture.png"})
        with patch.object(deploy_analytics, "COLLECTOR", self.root.parent), \
                patch.object(deploy_analytics, "FILES", [self.root.name]):
            files = list(deploy_analytics.collector_files())
            self.assertEqual({p.name for p in files}, {"app.mjs", "picture.png"})

    def test_both_editor_archives_only_include_build_outputs(self):
        required = {"index.html", "Phoenix.js", "Phoenix.wasm", "qtloader.js", ".htaccess", "Phoenix.wasm.br"}
        expected = required | {"studio/" + f for f in required}
        self.make(*expected, "studio/.env", "Phoenix.key", "studio/tmp.js", "custom.wasm", "data.sqlite")
        self.assertEqual(members(deploy_web.make_archive(self.root)), expected)
        self.assertEqual(members(deploy_cloud.archive([(".", self.root)], {})), expected)

    def test_mirror_requires_a_site_directory(self):
        self.assertEqual(deploy_files.web_root("/var/www/example.org/"), "/var/www/example.org")
        for unsafe in ("/", "/var/www/", "/var/www/site/../..", "/var/www/./", "/var/www//child"):
            with self.assertRaises(SystemExit):
                deploy_files.web_root(unsafe)

    def test_link_is_rejected(self):
        self.make("private.pem")
        try:
            (self.root / "site.js").symlink_to(self.root / "private.pem")
        except OSError:
            self.skipTest("Symlink creation unavailable")
        with self.assertRaises(SystemExit):
            deploy_files.check_path(self.root / "site.js")

    def test_all_tracked_site_and_app_assets_are_accounted_for(self):
        tracked = deploy_files.tracked_files()
        if tracked is None:
            self.skipTest("No Git index")
        site = {p.relative_to(deploy_files.ROOT).as_posix() for p in deploy_site.site_files()}
        self.assertEqual(site, {p for p in tracked if p.startswith("website/")})
        app = members(deploy_cloud.archive(deploy_cloud.APP, {}))
        for root, folder in deploy_cloud.APP:
            if folder.is_dir():
                self.assertEqual({p for p in app if p.startswith(root + "/")},
                                 {p for p in tracked if p.startswith(root + "/")})
