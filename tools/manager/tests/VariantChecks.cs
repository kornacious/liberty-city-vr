using System.Text;
using LibertyManager;

internal static class VariantChecks
{
    public static async Task Run(Func<string,Func<Task>,Task> test,Action<bool> check,string root)
    {
        var fixture=Path.Combine(root,"complete-variants");Directory.CreateDirectory(fixture);
        string Create(string id,string name) {
            var path=Path.Combine(fixture,name);Directory.CreateDirectory(path);
            foreach(var relative in VariantInstaller.Required) {var p=Paths.Child(path,relative);Directory.CreateDirectory(Path.GetDirectoryName(p)!);File.WriteAllText(p,id+relative);}
            VariantInstaller.Seal(path,id);
            check(!File.ReadAllBytes(Path.Combine(path,VariantInstaller.Marker)).Contains((byte)'\r'));
            return path;
        }
        await test("Complete variants coexist and replacement preserves other assets and personal state",()=>{
            var pc=Create("pc","source-pc");var xbox=Create("xbox","source-xbox");var destination=Path.Combine(fixture,"installed");Directory.CreateDirectory(destination);
            File.WriteAllText(Path.Combine(destination,"autosave.b"),"save");File.WriteAllText(Path.Combine(destination,"vr_settings.ini"),"selection");
            VariantInstaller.InstallLocal(destination,"pc",pc,default);VariantInstaller.InstallLocal(destination,"xbox",xbox,default);
            var oldXbox=File.ReadAllText(Path.Combine(destination,"variants/xbox/data/main.scm"));
            VariantInstaller.InstallLocal(destination,"pc",pc,default);
            check(File.ReadAllText(Path.Combine(destination,"variants/xbox/data/main.scm"))==oldXbox);
            check(File.ReadAllText(Path.Combine(destination,"autosave.b"))=="save"&&File.ReadAllText(Path.Combine(destination,"vr_settings.ini"))=="selection");return Task.CompletedTask;
        });
        await test("Variant checksum failure and cancellation cannot replace an installed variant",()=>{
            var source=Create("pc","bad-source");var destination=Path.Combine(fixture,"protected");VariantInstaller.InstallLocal(destination,"pc",source,default);
            var installed=Path.Combine(destination,"variants/pc/data/main.scm");var before=File.ReadAllText(installed);
            File.AppendAllText(Path.Combine(source,"data/main.scm"),"changed");
            try{VariantInstaller.InstallLocal(destination,"pc",source,default);throw new Exception("Accepted damaged variant");}catch(InvalidDataException){}
            check(File.ReadAllText(installed)==before);
            var valid=Create("pc","cancel-source");using var stop=new CancellationTokenSource();stop.Cancel();
            try{VariantInstaller.InstallLocal(destination,"pc",valid,stop.Token);throw new Exception("Ignored cancellation");}catch(OperationCanceledException){}
            check(File.ReadAllText(installed)==before);return Task.CompletedTask;
        });
        await test("Variant manifests reject missing required and unmanifested files",()=>{
            var source=Create("xbox","inventory-source");File.WriteAllText(Path.Combine(source,"extra.txt"),"extra");
            try{VariantInstaller.Validate(source,"xbox");throw new Exception("Accepted extra file");}catch(InvalidDataException){}
            File.Delete(Path.Combine(source,"models/frontend.txd"));
            try{VariantInstaller.Seal(source,"xbox");throw new Exception("Accepted missing frontend");}catch(InvalidDataException){}
            return Task.CompletedTask;
        });
        byte[] Gxt(params (string Key,string Value)[] entries) {
            using var keys=new MemoryStream();using var data=new MemoryStream();using var k=new BinaryWriter(keys,Encoding.ASCII,true);
            foreach(var (key,value) in entries){k.Write((int)data.Length);var n=new byte[8];Encoding.ASCII.GetBytes(key).CopyTo(n,0);k.Write(n);data.Write(Encoding.Unicode.GetBytes(value+"\0"));}
            using var result=new MemoryStream();using var w=new BinaryWriter(result);w.Write("TKEY"u8);w.Write((int)keys.Length);w.Write(keys.ToArray());w.Write("TDAT"u8);w.Write((int)data.Length);w.Write(data.ToArray());return result.ToArray();
        }
        await test("GXT merge preserves Xbox strings while adding missing port menu labels",()=>{
            var target=Path.Combine(fixture,"xbox.gxt");var port=Path.Combine(fixture,"port.gxt");File.WriteAllBytes(target,Gxt(("HELLO","Xbox text")));File.WriteAllBytes(port,Gxt(("HELLO","PC text"),("FE_TEST","Port setting")));
            GxtMerge.Merge(target,port);var result=GxtMerge.Read(File.ReadAllBytes(target));check(result.Count==2);
            check(Encoding.Unicode.GetString(result["HELLO"])=="Xbox text\0"&&Encoding.Unicode.GetString(result["FE_TEST"])=="Port setting\0");
            var before=File.ReadAllBytes(target);File.WriteAllBytes(port,[1,2,3]);
            try{GxtMerge.Merge(target,port);throw new Exception("Accepted malformed GXT");}catch(InvalidDataException){}
            check(File.ReadAllBytes(target).SequenceEqual(before));return Task.CompletedTask;
        });
        await test("Asset verification inspects local variants, repairs individual files, and parses Quest verify output", async () =>
        {
            var repo = Path.Combine(fixture, "verify-repo");
            Directory.CreateDirectory(Path.Combine(repo, "overlay/gamefiles/models/vrhands"));
            Directory.CreateDirectory(Path.Combine(repo, "overlay/android/app/src/main/assets"));
            File.WriteAllText(Path.Combine(repo, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh"), "hand-1");
            File.WriteAllText(Path.Combine(repo, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini"), "bundled-1");

            var pcSource = Path.Combine(fixture, "verify-retail");
            foreach (var dir in new[] { "data", "TEXT", "anim", "models", "movies", "Audio" })
                Directory.CreateDirectory(Path.Combine(pcSource, dir));
            foreach (var rel in VariantInstaller.Required)
            {
                var p = Path.Combine(pcSource, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "source-" + rel);
            }

            var variantDir = Create("pc", "inspected-pc");
            foreach (var rel in VariantInstaller.Required) File.WriteAllText(Paths.Child(variantDir, rel), "source-" + rel);
            var hPath = Paths.Child(variantDir, "models/vrhands/bighandleft.uxrh");
            Directory.CreateDirectory(Path.GetDirectoryName(hPath)!);
            File.WriteAllText(hPath, "hand-1");
            File.WriteAllText(Paths.Child(variantDir, "vehicle_placements.bundled.ini"), "bundled-1");
            VariantInstaller.Seal(variantDir, "pc", VariantInstaller.BuildMetadata("pc", repo, null, false, false));

            var ok = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            check(ok.State == VariantInstallState.UpToDate);

            File.WriteAllText(Path.Combine(repo, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh"), "hand-2");
            var portOnly = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            check(portOnly.State == VariantInstallState.PortRefreshOnly && portOnly.OutdatedPortFiles.ContainsKey("models/vrhands/bighandleft.uxrh"));

            using var log = new PrivateLog();
            await AssetVerification.RepairOrRefreshLocalVariant(variantDir, portOnly, new ManagerSettings { Repository = repo }, new ActionOptions(), repo, null, new VerifyRunner(), log, default);
            check(File.ReadAllText(hPath) == "hand-2");
            check(AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false).State == VariantInstallState.UpToDate);

            File.WriteAllText(Paths.Child(variantDir, "data/handling.cfg"), "broken");
            var broken = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            check(broken.State == VariantInstallState.Repairable && broken.MissingOrCorruptRetailFiles.SequenceEqual(["data/handling.cfg"]));
            await AssetVerification.RepairOrRefreshLocalVariant(variantDir, broken, new ManagerSettings { Repository = repo, GameDirectory = pcSource }, new ActionOptions(), repo, null, new VerifyRunner(), log, default);
            check(File.ReadAllText(Paths.Child(variantDir, "data/handling.cfg")) == "source-data/handling.cfg");
            check(AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false).State == VariantInstallState.UpToDate);

            var expectedRemote = new Dictionary<string, string>
            {
                ["data/main.scm"] = "AAAA",
                ["models/gta3.img"] = "BBBB",
                ["text/american.gxt"] = "CCCC"
            };
            var remoteOut = "aaaa  ./data/main.scm\nBADHASH  models/gta3.img\nMISSING  text/american.gxt\n";
            var mismatches = QuestDevice.ParseRemoteVerifyOutput(expectedRemote, remoteOut);
            check(mismatches.SequenceEqual(["models/gta3.img", "text/american.gxt"]));
        });
        await test("Tri-Pack III and Upstate verification skips valid installs and detects single-file tampering", async () =>
        {
            var mod = CuratedMods.Upstate;
            var modRoot = Path.Combine(fixture, "mod-skip");
            var data = Path.Combine(modRoot, "data");
            var app = Path.Combine(modRoot, "app");
            var user = Path.Combine(modRoot, "user");
            Directory.CreateDirectory(data); Directory.CreateDirectory(app); Directory.CreateDirectory(user);
            File.WriteAllText(Path.Combine(data, ".libertyvr-pcvr-data"), "");
            File.WriteAllText(Path.Combine(app, ".portable-pcvr"), "WindowsPcvr");
            File.WriteAllText(Path.Combine(app, "libertyvr-game.exe"), "game");
            File.WriteAllText(Path.Combine(app, PcvrMods.Capabilities), mod.Capability + "\n");
            File.WriteAllText(Path.Combine(app, PcvrMods.Engine), "engine");
            var prepared = Path.Combine(modRoot, "prepared-upstate");
            foreach (var rel in CuratedMods.Required)
            {
                var p = Paths.Child(prepared, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "upstate-" + rel);
            }
            var modFiles = CuratedMods.Required.ToDictionary(p => p, p => Digests.Sha256(Paths.Child(prepared, p)));
            File.WriteAllText(Path.Combine(prepared, CuratedMods.Manifest),
                System.Text.Json.JsonSerializer.Serialize(new ModPackage(mod.Id, mod.Version, mod.Sha256, modFiles)));

            var paths = new PcvrPaths(app, data, user);
            PcvrMods.Install(paths, mod, prepared, default);
            check(AssetVerification.InspectInstalledLocalMod(data, mod).State == ModInstallState.UpToDate);
            using var log = new PrivateLog();
            var skipped = await PcvrMods.InstallOrRepair(paths, mod, () => throw new Exception("Should not prepare when valid"), false, log, default);
            check(skipped.Installed && skipped.Enabled);

            var scm = Paths.Child(data, "mods/" + mod.Id + "/data/main.scm");
            File.WriteAllText(scm, "tampered");
            var repairable = AssetVerification.InspectInstalledLocalMod(data, mod);
            check(repairable.State == ModInstallState.Repairable && repairable.MismatchedFiles.SequenceEqual(["data/main.scm"]));
            var repaired = await PcvrMods.InstallOrRepair(paths, mod, () => Task.FromResult(prepared), false, log, default);
            check(repaired.Installed && File.ReadAllText(scm) == "upstate-data/main.scm");

            // Tri-Pack III full 40-line inventory check
            var pcDir = Paths.Child(data, "variants/pc");
            foreach (var rel in new[] { "data/default.dat", "data/default.ide", "models/gta3.dir" })
            {
                var p = Paths.Child(pcDir, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "base-" + rel);
            }
            var triDir = Paths.Child(data, "mods/tri-pack-iii");
            string[] triFiles = [
                "models/tripack.img", "models/tripack.dir",
                "data/default.dat", "data/default.ide", "models/generic/triwheels.dff", "models/generic/triwheels.txd",
                "models/tripack-beta.dir", "data/carcols-beta.dat", "models/coll/vehicles.col", "data/carcols.dat",
                "models/hud.txd", "models/tripack-radar.img", "models/tripack-radar.dir",
                "models/generic/weapons.dff", "models/generic/weapons.txd",
                "data/handling-tripack.cfg", "data/carcols-tripack.dat", "data/carcols-tripack-beta.dat", "models/coll/vehicles-tripack.col",
                "models/tripack-patriot-1.img", "models/tripack-patriot-1.dir",
                "models/tripack-patriot-2.img", "models/tripack-patriot-2.dir",
                "models/tripack-patriot-3.img", "models/tripack-patriot-3.dir",
                "models/tripack-patriot-4.img", "models/tripack-patriot-4.dir",
                "models/tripack-patriot-5.img", "models/tripack-patriot-5.dir",
                "models/tripack-cuban-1.img", "models/tripack-cuban-1.dir",
                "models/fonts.txd", "models/particle.txd", "data/particle.cfg",
                "models/tripack-claude.img", "models/tripack-claude.dir"
            ];
            var inv = new List<string> { "LCVR_TRI_PACK_PC_16" };
            foreach (var rel in new[] { "data/default.dat", "data/default.ide", "models/gta3.dir" })
                inv.Add(Digests.Sha256(Paths.Child(pcDir, rel)));
            foreach (var rel in triFiles)
            {
                var p = Paths.Child(triDir, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "tri-" + rel);
                inv.Add(Digests.Sha256(p));
            }
            File.WriteAllLines(Paths.Child(triDir, "inventory.txt"), inv);
            check(PcvrTriPack.ValidateInstalled(data));
            File.WriteAllText(Paths.Child(triDir, "models/hud.txd"), "corrupt-hud");
            check(!PcvrTriPack.ValidateInstalled(data));
        });
    }

    private sealed class VerifyRunner : ICommandRunner
    {
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null) =>
            Task.FromResult(new CommandResult(0, ""));
    }
}
