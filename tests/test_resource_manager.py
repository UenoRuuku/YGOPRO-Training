"""Direct-path resource tests using the production C++ implementation; no GUI."""
from pathlib import Path
from contextlib import closing
import sqlite3, subprocess, tempfile, unittest, zipfile, shutil
ROOT=Path(__file__).resolve().parent.parent
EXE=ROOT/"bin/release/x64/ResourceManagerTests.exe"
def make_db(path,schema=True):
    path.parent.mkdir(parents=True,exist_ok=True)
    with closing(sqlite3.connect(path)) as db:
        if schema:
            db.execute("CREATE TABLE datas(id INTEGER PRIMARY KEY, ot, alias, setcode, type, atk, def, level, race, attribute, category)")
            db.execute("CREATE TABLE texts(id INTEGER PRIMARY KEY, name, desc,"+",".join("str%d"%i for i in range(1,17))+")")
            db.execute("INSERT INTO datas VALUES(42,1,0,0,1,1000,1000,4,1,1,0)")
            db.execute("INSERT INTO texts(id,name,desc) VALUES(42,'fixture','fixture')")
        else: db.execute("CREATE TABLE incompatible(id)")
        db.commit()
class ResourceTests(unittest.TestCase):
    def setUp(self):
        (ROOT/"build-tools").mkdir(exist_ok=True)
        self.temp=tempfile.TemporaryDirectory(prefix="ygo-direct-",dir=ROOT/"build-tools")
        self.base=Path(self.temp.name);self.home=self.base/"training";self.home.mkdir()
        self.source=self.base/"original \u539f\u7248";make_db(self.source/"cards.cdb")
        (self.source/"strings.conf").write_text("!system 1 fixture\n")
        (self.source/"lflist.conf").write_text("!fixture\n")
        (self.source/"script").mkdir()
        for name in ("constant.lua","utility.lua","procedure.lua","c42.lua"): (self.source/"script"/name).write_text("-- original "+name)
        (self.source/"pics/field").mkdir(parents=True);(self.source/"pics/42.jpg").write_bytes(b"external-picture")
        (self.source/"pics/field/42.png").write_bytes(b"external-field")
        (self.source/"sound").mkdir();(self.source/"sound/summon.wav").write_bytes(b"external-audio")
        (self.source/"expansions").mkdir()
    def tearDown(self): self.temp.cleanup()
    def run_manager(self,mode,source=None,success=True):
        result=subprocess.run([str(EXE),str(self.home),mode]+([str(source)] if source is not None else []),capture_output=True,encoding="utf-8",timeout=60)
        self.assertEqual(result.returncode,0 if success else 1,result.stdout+result.stderr);return result.stdout
    def test_save_only_path_unicode_and_original_unchanged(self):
        before={p.relative_to(self.source):p.read_bytes() for p in self.source.rglob("*") if p.is_file()}
        self.run_manager("save",self.source);text=self.run_manager("load")
        self.assertIn("PICTURE=external-picture",text);self.assertIn("FIELD=external-field",text)
        self.assertIn(str(self.source/"cards.cdb"),text);self.assertIn(str(self.source/"sound/summon.wav"),text)
        self.assertEqual([p.name for p in self.home.iterdir()],["resources.conf"])
        self.assertEqual(before,{p.relative_to(self.source):p.read_bytes() for p in self.source.rglob("*") if p.is_file()})
    def test_archive_scripts_database_and_picture_direct(self):
        make_db(self.base/"extra.cdb")
        with zipfile.ZipFile(self.source/"expansions/cards.ypk","w",zipfile.ZIP_DEFLATED) as z:
            z.writestr("new.cdb",(self.base/"extra.cdb").read_bytes());z.writestr("script/c42.lua","-- archived logic")
            z.writestr("extra.conf","!system 2 archive");z.writestr("pics/42.jpg","archive-picture")
        self.run_manager("save",self.source);text=self.run_manager("load")
        self.assertIn("SCRIPT=-- archived logic",text);self.assertIn("ARCHIVEDB=new.cdb",text)
        self.assertIn("PICTURE=archive-picture",text);self.assertFalse((self.home/".resources").exists())
    def test_script_and_missing_script_cached_until_restart(self):
        self.run_manager("save",self.source);self.assertIn("remain stable",self.run_manager("cache"))
    def test_new_launch_reads_original_changes(self):
        self.run_manager("save",self.source);config=(self.home/"resources.conf").read_bytes()
        self.assertIn("-- original c42.lua",self.run_manager("load"))
        (self.source/"script/c42.lua").write_text("-- original updated")
        self.assertIn("SCRIPT=-- original updated",self.run_manager("load"))
        self.assertEqual(config,(self.home/"resources.conf").read_bytes())
    def test_save_does_not_switch_active_source(self):
        self.run_manager("save",self.source);new=self.base/"new original";shutil.copytree(self.source,new)
        self.assertIn("unchanged until restart",self.run_manager("active-save",new))
        self.assertIn(str(new/"cards.cdb"),self.run_manager("load"))
    def test_invalid_path_keeps_previous_configuration(self):
        self.run_manager("save",self.source);before=(self.home/"resources.conf").read_bytes()
        self.run_manager("save",self.base/"missing",success=False)
        self.assertEqual(before,(self.home/"resources.conf").read_bytes());self.run_manager("load")
    def test_corrupt_and_incompatible_main_database(self):
        (self.source/"cards.cdb").write_bytes(b"not sqlite");self.run_manager("check",self.source,success=False)
        (self.source/"cards.cdb").unlink();make_db(self.source/"cards.cdb",False)
        self.run_manager("save",self.source,success=False);self.assertFalse((self.home/"resources.conf").exists())
    def test_live_journal_rejected_without_source_writes(self):
        (self.source/"cards.cdb-wal").write_bytes(b"active");self.run_manager("save",self.source,success=False)
        self.assertFalse((self.home/"resources.conf").exists())
    def test_missing_required_helper_rejected(self):
        (self.source/"script/procedure.lua").unlink();self.run_manager("save",self.source,success=False)
    def test_no_whole_script_scan_or_disk_copy(self):
        # A large, unused script must never be opened, hashed or copied during path configuration.
        with (self.source/"script/unused.lua").open("wb") as f: f.truncate(64*1024*1024)
        self.run_manager("save",self.source);self.run_manager("check",self.source)
        self.assertEqual([p.name for p in self.home.iterdir()],["resources.conf"])
    def test_legacy_snapshot_configuration_uses_original_path(self):
        (self.home/"resources.conf").write_text("YGOPRO-Training resources 1\n"+str(self.source)+"\nsnapshot-no-longer-needed\nlegacy-hash\n",encoding="utf-8")
        self.assertIn(str(self.source/"cards.cdb"),self.run_manager("load"))
    def test_missing_source_requires_relink(self):
        self.run_manager("save",self.source);self.source.rename(self.base/"moved")
        self.run_manager("load",success=False)
    def test_source_and_training_folder_separate(self):
        for p in (self.home,self.base,self.home/"nested"):self.run_manager("save",p,success=False)
    def test_audio_fallback(self):
        (self.source/"sound/summon.wav").unlink();(self.home/"sound").mkdir();(self.home/"sound/summon.wav").write_bytes(b"fallback")
        self.run_manager("save",self.source);self.assertIn(str(self.home/"sound/summon.wav"),self.run_manager("load"))
    def test_damaged_archive_reports_load_error(self):
        (self.source/"expansions/bad.ypk").write_bytes(b"bad zip")
        self.run_manager("save",self.source);self.run_manager("load",success=False)
if __name__=="__main__":unittest.main(verbosity=2)
