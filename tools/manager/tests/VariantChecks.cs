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
            var retailDirs = new[] { "data", "TEXT", "anim", "models", "movies", "Audio" }
                .ToDictionary(d => d, d => Directory.CreateDirectory(Path.Combine(pcSource, d)).FullName, StringComparer.OrdinalIgnoreCase);
            foreach (var rel in VariantInstaller.Required)
            {
                var slash = rel.IndexOf('/');
                var p = slash > 0 && retailDirs.TryGetValue(rel[..slash], out var dir)
                    ? Path.Combine(dir, rel[(slash + 1)..])
                    : Path.Combine(pcSource, rel);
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

            var strayFile = Paths.Child(variantDir, "vehicle_placements.live.ini");
            File.WriteAllText(strayFile, "stray");
            var unexpected = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            check(unexpected.State == VariantInstallState.FullReinstallNeeded &&
                  unexpected.UnexpectedFiles.SequenceEqual(["vehicle_placements.live.ini"]) &&
                  unexpected.Reason.Contains("vehicle_placements.live.ini", StringComparison.Ordinal));
            File.Delete(strayFile);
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
        await test("Mixed-case port files, Quest refresh/repair ADB commands, and ADB install error formatting", async () =>
        {
            var repo = Path.Combine(fixture, "case-repo");
            Directory.CreateDirectory(Path.Combine(repo, "overlay/gamefiles/models/vrhands"));
            Directory.CreateDirectory(Path.Combine(repo, "overlay/android/app/src/main/assets"));
            var leftHand = Path.Combine(repo, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh");
            var claudeAlbedo = Path.Combine(repo, "overlay/gamefiles/models/vrhands/ClaudeHandsAlbedo.png");
            var sourceMd = Path.Combine(repo, "overlay/gamefiles/models/vrhands/SOURCE.md");
            var licenseTxt = Path.Combine(repo, "overlay/gamefiles/models/vrhands/ULTIMATEXR_LICENSE.txt");
            var bundledIni = Path.Combine(repo, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            File.WriteAllText(leftHand, "hand-1");
            File.WriteAllText(claudeAlbedo, "claude-1");
            File.WriteAllText(sourceMd, "source-1");
            File.WriteAllText(licenseTxt, "license-1");
            File.WriteAllText(bundledIni, "bundled-1");

            var variantDir = Create("pc", "case-variant");
            foreach (var (rel, content) in new[]
            {
                ("models/vrhands/bighandleft.uxrh", "hand-1"),
                ("models/vrhands/ClaudeHandsAlbedo.png", "claude-1"),
                ("models/vrhands/SOURCE.md", "source-1"),
                ("models/vrhands/ULTIMATEXR_LICENSE.txt", "license-1"),
                ("vehicle_placements.bundled.ini", "bundled-1")
            })
            {
                var dest = Paths.Child(variantDir, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                File.WriteAllText(dest, content);
            }
            VariantInstaller.Seal(variantDir, "pc", VariantInstaller.BuildMetadata("pc", repo, null, false, false));

            check(AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false).State == VariantInstallState.UpToDate);

            // Lowercase legacy key with matching hash should not false-positive either.
            var legacyLowerVariant = Create("pc", "case-legacy-lower");
            foreach (var (rel, content) in new[]
            {
                ("models/vrhands/bighandleft.uxrh", "hand-1"),
                ("models/vrhands/claudehandsalbedo.png", "claude-1"),
                ("models/vrhands/source.md", "source-1"),
                ("models/vrhands/ultimatexr_license.txt", "license-1"),
                ("vehicle_placements.bundled.ini", "bundled-1")
            })
            {
                var dest = Paths.Child(legacyLowerVariant, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                File.WriteAllText(dest, content);
            }
            VariantInstaller.Seal(legacyLowerVariant, "pc", VariantInstaller.BuildMetadata("pc", repo, null, false, false));
            check(AssetVerification.InspectLocalVariant(legacyLowerVariant, "pc", repo, null, false, false, false).State == VariantInstallState.UpToDate);

            // Updating mixed-case file refreshes under its existing key without duplicating keys.
            File.WriteAllText(claudeAlbedo, "claude-2");
            var mixedOutdated = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            check(mixedOutdated.State == VariantInstallState.PortRefreshOnly);
            check(mixedOutdated.OutdatedPortFiles.Count == 1 && mixedOutdated.OutdatedPortFiles.ContainsKey("models/vrhands/ClaudeHandsAlbedo.png"));

            using var log = new PrivateLog();
            await AssetVerification.RepairOrRefreshLocalVariant(variantDir, mixedOutdated, new ManagerSettings { Repository = repo }, new ActionOptions(), repo, null, new VerifyRunner(), log, default);
            var updatedHashes = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(Paths.Child(variantDir, VariantInstaller.HashesFile)))!;
            check(updatedHashes.ContainsKey("models/vrhands/ClaudeHandsAlbedo.png"));
            check(!updatedHashes.ContainsKey("models/vrhands/claudehandsalbedo.png"));
            check(AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false).State == VariantInstallState.UpToDate);

            // ApplyQuestPortRefresh & ApplyQuestTargetedRepair must use SaveProvider mkdir and never chmod/mkdir -p.
            File.WriteAllText(claudeAlbedo, "claude-3");
            var questInspection = AssetVerification.InspectLocalVariant(variantDir, "pc", repo, null, false, false, false);
            var questRunner = new FakeQuestRunner();
            var remoteRoot = $"{QuestDevice.GameData}/variants/pc";
            questRunner.SeedText($"{remoteRoot}/{VariantInstaller.Marker}", File.ReadAllText(Paths.Child(variantDir, VariantInstaller.Marker)));
            var device = new QuestDevice(questRunner, log, "adb", "personal");

            await AssetVerification.ApplyQuestPortRefresh(device, questInspection, repo, null, log, default);
            check(questRunner.Commands.Any(c => c.Contains("content", StringComparison.Ordinal) && c.Contains("mkdir", StringComparison.Ordinal) && c.Contains(QuestDevice.SaveUri, StringComparison.Ordinal)));
            check(!questRunner.Commands.Any(c => c.Contains("chmod", StringComparison.Ordinal) || c.Contains("mkdir -p", StringComparison.Ordinal)));

            // ApplyQuestTargetedRepair check.
            File.WriteAllText(Paths.Child(variantDir, "models/vrhands/ClaudeHandsAlbedo.png"), "claude-3");
            VariantInstaller.Seal(variantDir, "pc", VariantInstaller.BuildMetadata("pc", repo, null, false, false));
            var repairInspection = new VariantInspection(
                "pc", VariantInstallState.Repairable,
                new Dictionary<string, string> { ["models/vrhands/ClaudeHandsAlbedo.png"] = claudeAlbedo },
                ["data/handling.cfg"], [], [], false, false, false, "repair needed");
            var repairRunner = new FakeQuestRunner();
            var repairDevice = new QuestDevice(repairRunner, log, "adb", "personal");
            await AssetVerification.ApplyQuestTargetedRepair(repairDevice, repairInspection, variantDir, log, default);
            check(repairRunner.Commands.Any(c => c.Contains("content", StringComparison.Ordinal) && c.Contains("mkdir", StringComparison.Ordinal) && c.Contains(QuestDevice.SaveUri, StringComparison.Ordinal)));
            check(!repairRunner.Commands.Any(c => c.Contains("chmod", StringComparison.Ordinal) || c.Contains("mkdir -p", StringComparison.Ordinal)));

            // FormatAdbInstallError checks.
            check(Workflows.FormatAdbInstallError("Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE: signature]")
                .Contains("different signing key", StringComparison.Ordinal));
            check(Workflows.FormatAdbInstallError("Failure [INSTALL_FAILED_VERSION_DOWNGRADE]")
                .Contains("newer game version", StringComparison.Ordinal));
            check(Workflows.FormatAdbInstallError("Failure [INSTALL_FAILED_INSUFFICIENT_STORAGE]")
                .Contains("storage", StringComparison.Ordinal));
            var permissionDeniedMsg = Workflows.FormatAdbInstallError("adb: failed to install foo.apk: Failure [INSTALL_PARSE_FAILED_MANIFEST_MALFORMED: secret-serial-123]");
            check(permissionDeniedMsg == "The headset did not accept the application (INSTALL_PARSE_FAILED_MANIFEST_MALFORMED).");
            check(!permissionDeniedMsg.Contains("secret-serial-123", StringComparison.Ordinal));
            check(Workflows.FormatAdbInstallError("unknown error text") == "The headset did not accept the application.");
        });
        await test("ASTC v2 alpha-weighted mip downsampling, block-size tiering, and pipeline version bump", () =>
        {
            // 2x2 BGRA image: one opaque bright green leaf texel + three transparent black texels.
            // Plain averaging would darken green to 64 (black halo); alpha-weighted filtering keeps 255.
            byte[] leaf = [
                0, 255, 0, 255,   0, 0, 0, 0,
                0, 0, 0, 0,       0, 0, 0, 0
            ];
            var mip = AstcTextureCache.DownsampleAlphaWeightedBgra(leaf, 2, 2, 1, 1);
            check(mip.Length == 4 && mip[0] == 0 && mip[1] == 255 && mip[2] == 0 && mip[3] == 64);

            // Fully transparent 2x2 falls back to plain RGB average with zero alpha.
            byte[] empty = [
                20, 40, 60, 0,    20, 40, 60, 0,
                20, 40, 60, 0,    20, 40, 60, 0
            ];
            var emptyMip = AstcTextureCache.DownsampleAlphaWeightedBgra(empty, 2, 2, 1, 1);
            check(emptyMip[0] == 20 && emptyMip[1] == 40 && emptyMip[2] == 60 && emptyMip[3] == 0);

            // Block-size tiering: UI -> 4x4, LOD skyline -> 8x8, world/neo -> 6x6.
            check(AstcTextureCache.SelectBlockDim("models/frontend.txd", 256, 256) == 4);
            check(AstcTextureCache.SelectBlockDim("models/fonts.txd", 256, 256) == 4);
            check(AstcTextureCache.SelectBlockDim("models/hud.txd", 128, 128) == 4);
            check(AstcTextureCache.SelectBlockDim("lodind.txd", 64, 64) == 8);
            check(AstcTextureCache.SelectBlockDim("com_lod.txd", 128, 128) == 8);
            check(AstcTextureCache.SelectBlockDim("lodind.txd", 4, 4) == 6);
            check(AstcTextureCache.SelectBlockDim("neo/neo.txd", 256, 256) == 6);
            check(AstcTextureCache.SelectBlockDim("models/generic.txd", 256, 256) == 6);

            check(VariantInstaller.AstcPipelineVersion == 2);
            return Task.CompletedTask;
        });

        await test("AstcTextureCache encodes base variant plus Quest-compatible mod textures and skips PCVR-only/malformed mods", async () =>
        {
            var astcRoot = Path.Combine(fixture, "astc-mods");
            var variantDir = Path.Combine(astcRoot, "variants", "pc");
            var dataRoot = Path.Combine(astcRoot, "pcvr-data");
            Directory.CreateDirectory(Path.Combine(variantDir, "models"));

            static byte[] MakeD3d8(int width, int height, byte seed)
            {
                var pixels = width * height * 4;
                var d = new byte[88 + 4 + pixels];
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(0, 4), 8);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(72, 4), 0x0500);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt16LittleEndian(d.AsSpan(80, 2), (ushort)width);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt16LittleEndian(d.AsSpan(82, 2), (ushort)height);
                d[84] = 32; d[85] = 1; d[86] = 4; d[87] = 0;
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(88, 4), (uint)pixels);
                for (int i = 0; i < pixels; i += 4) { d[92 + i] = seed; d[92 + i + 1] = 128; d[92 + i + 2] = 64; d[92 + i + 3] = 255; }
                return d;
            }
            static byte[] WrapTxd(byte[] d3d8)
            {
                static byte[] Chunk(uint type, byte[] body)
                {
                    var b = new byte[12 + body.Length];
                    System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(0, 4), type);
                    System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(4, 4), (uint)body.Length);
                    System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(8, 4), 0x0800FFFFu);
                    Buffer.BlockCopy(body, 0, b, 12, body.Length);
                    return b;
                }
                var texNative = Chunk(0x15, Chunk(0x01, d3d8));
                var txdHeader = Chunk(0x01, [1, 0, 0, 0]);
                var body = new byte[txdHeader.Length + texNative.Length];
                Buffer.BlockCopy(txdHeader, 0, body, 0, txdHeader.Length);
                Buffer.BlockCopy(texNative, 0, body, txdHeader.Length, texNative.Length);
                return Chunk(0x16, body);
            }

            var baseTex = MakeD3d8(8, 8, 10);
            var upstateTex = MakeD3d8(8, 8, 20);
            var customTex = MakeD3d8(8, 8, 30);
            var pcvrOnlyTex = MakeD3d8(8, 8, 40);
            var triPackTex = MakeD3d8(8, 8, 50);

            File.WriteAllBytes(Path.Combine(variantDir, "models", "base.txd"), WrapTxd(baseTex));

            var stagedUpstate = Path.Combine(astcRoot, "staged-upstate");
            Directory.CreateDirectory(Path.Combine(stagedUpstate, "models"));
            File.WriteAllBytes(Path.Combine(stagedUpstate, "models", "upstate.txd"), WrapTxd(upstateTex));

            var customMod = Path.Combine(dataRoot, "mods", "quest-roads");
            Directory.CreateDirectory(Path.Combine(customMod, "models"));
            File.WriteAllText(Path.Combine(customMod, "mod.json"), """{"id":"quest-roads","name":"Quest Roads","platform":"both"}""");
            File.WriteAllBytes(Path.Combine(customMod, "models", "roads.txd"), WrapTxd(customTex));

            var pcvrOnlyMod = Path.Combine(dataRoot, "mods", "pcvr-dds-pack");
            Directory.CreateDirectory(Path.Combine(pcvrOnlyMod, "models"));
            File.WriteAllText(Path.Combine(pcvrOnlyMod, "mod.json"), """{"id":"pcvr-dds-pack","name":"PCVR DDS","platform":"pcvr"}""");
            File.WriteAllBytes(Path.Combine(pcvrOnlyMod, "models", "dds_dummy.txd"), WrapTxd(pcvrOnlyTex));

            var triPackMod = Path.Combine(dataRoot, "mods", PcvrTriPack.Id);
            Directory.CreateDirectory(Path.Combine(triPackMod, "models"));
            File.WriteAllBytes(Path.Combine(triPackMod, "models", "tripack.txd"), WrapTxd(triPackTex));

            var brokenMod = Path.Combine(dataRoot, "mods", "broken-mod");
            Directory.CreateDirectory(Path.Combine(brokenMod, "models"));
            File.WriteAllBytes(Path.Combine(brokenMod, "models", "bad.img"), new byte[16]);
            File.WriteAllBytes(Path.Combine(brokenMod, "models", "bad.dir"), new byte[7]);

            var hiddenStaging = Path.Combine(dataRoot, "mods", ".incoming-staging");
            Directory.CreateDirectory(Path.Combine(hiddenStaging, "models"));
            File.WriteAllBytes(Path.Combine(hiddenStaging, "models", "tmp.txd"), WrapTxd(MakeD3d8(8, 8, 60)));

            var discovered = VariantInstaller.DiscoverModRootsForAstc(dataRoot, stagedUpstate);
            check(discovered.Contains(Path.GetFullPath(stagedUpstate), StringComparer.FromComparison(Paths.Comparison)));
            check(discovered.Contains(Path.GetFullPath(customMod), StringComparer.FromComparison(Paths.Comparison)));
            check(!discovered.Contains(Path.GetFullPath(pcvrOnlyMod), StringComparer.FromComparison(Paths.Comparison)));
            check(!discovered.Contains(Path.GetFullPath(triPackMod), StringComparer.FromComparison(Paths.Comparison)));
            check(!discovered.Contains(Path.GetFullPath(hiddenStaging), StringComparer.FromComparison(Paths.Comparison)));

            using var log = new PrivateLog();
            await AstcTextureCache.Build(variantDir, "fake-astcenc", new FakeAstcRunner(), log, default, discovered);

            var cachePath = Path.Combine(variantDir, PreLaunchAssets.AstcCacheFileName);
            check(File.Exists(cachePath));
            var bytes = File.ReadAllBytes(cachePath);
            check(System.Text.Encoding.ASCII.GetString(bytes, 0, 8) == "LCVASTC2");
            var indexOffset = System.Buffers.Binary.BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(8, 8));
            var count = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(16, 4));
            check(count == 3);
            var keys = new HashSet<string>(StringComparer.Ordinal);
            for (int i = 0; i < count; i++)
                keys.Add(System.Text.Encoding.ASCII.GetString(bytes, (int)indexOffset + i * 82, 64));
            check(keys.Contains(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(baseTex))));
            check(keys.Contains(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(upstateTex))));
            check(keys.Contains(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(customTex))));
            check(!keys.Contains(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(pcvrOnlyTex))));
            check(!keys.Contains(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(triPackTex))));
        });
    }

    private sealed class FakeAstcRunner : ICommandRunner
    {
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var list = args.ToArray();
            var tgaPath = list[1];
            var astcPath = list[2];
            var blockDim = int.Parse(list[3].Split('x')[0]);
            var tga = File.ReadAllBytes(tgaPath);
            int w = System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(tga.AsSpan(12, 2));
            int h = System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(tga.AsSpan(14, 2));
            int blockBytes = ((w + blockDim - 1) / blockDim) * ((h + blockDim - 1) / blockDim) * 16;
            var outBytes = new byte[16 + blockBytes];
            System.Buffers.Binary.BinaryPrimitives.WriteUInt32LittleEndian(outBytes.AsSpan(0, 4), 0x5CA1AB13u);
            outBytes[4] = (byte)blockDim;
            outBytes[5] = (byte)blockDim;
            outBytes[6] = 1;
            outBytes[7] = (byte)(w & 0xFF); outBytes[8] = (byte)((w >> 8) & 0xFF); outBytes[9] = (byte)((w >> 16) & 0xFF);
            outBytes[10] = (byte)(h & 0xFF); outBytes[11] = (byte)((h >> 8) & 0xFF); outBytes[12] = (byte)((h >> 16) & 0xFF);
            outBytes[13] = 1;
            File.WriteAllBytes(astcPath, outBytes);
            return Task.FromResult(new CommandResult(0, ""));
        }
    }

    private sealed class VerifyRunner : ICommandRunner
    {
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null) =>
            Task.FromResult(new CommandResult(0, ""));
    }

    private sealed class FakeQuestRunner : ICommandRunner
    {
        private readonly Dictionary<string, string> remoteTexts = new(StringComparer.Ordinal);
        private readonly Dictionary<string, string> remoteHashes = new(StringComparer.Ordinal);
        public List<string> Commands { get; } = [];

        public void SeedText(string remotePath, string content)
        {
            remoteTexts[remotePath] = content;
            var bytes = Encoding.UTF8.GetBytes(content);
            remoteHashes[remotePath] = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes));
        }

        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var argList = args.ToArray();
            Commands.Add(string.Join(" ", argList));
            if (argList.Length >= 5 && argList[2] == "push")
            {
                var local = argList[3];
                var remote = argList[4];
                remoteHashes[remote] = Digests.Sha256(local);
                remoteTexts[remote] = File.ReadAllText(local);
                return Task.FromResult(new CommandResult(0, ""));
            }
            if (argList.Length >= 4 && argList[2] == "shell")
            {
                var shellCmd = argList[3];
                if (shellCmd.Contains("echo EXISTS", StringComparison.Ordinal))
                {
                    var match = remoteTexts.Keys.FirstOrDefault(k => shellCmd.Contains("'" + k + "'", StringComparison.Ordinal));
                    return Task.FromResult(match is not null ? new CommandResult(0, "EXISTS\n") : new CommandResult(1, ""));
                }
                if (shellCmd.StartsWith("cat ", StringComparison.Ordinal))
                {
                    var match = remoteTexts.FirstOrDefault(p => shellCmd.Contains("'" + p.Key + "'", StringComparison.Ordinal));
                    return Task.FromResult(match.Key is not null ? new CommandResult(0, match.Value) : new CommandResult(1, ""));
                }
                if (shellCmd.StartsWith("sha256sum ", StringComparison.Ordinal))
                {
                    var match = remoteHashes.FirstOrDefault(p => shellCmd.Contains("'" + p.Key + "'", StringComparison.Ordinal));
                    return Task.FromResult(match.Key is not null
                        ? new CommandResult(0, $"{match.Value.ToLowerInvariant()}  {match.Key}\n")
                        : new CommandResult(1, ""));
                }
            }
            return Task.FromResult(new CommandResult(0, ""));
        }
    }
}
