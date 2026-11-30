using LibertyManager;
using Terminal.Gui.App;
using Terminal.Gui.Input;
using Terminal.Gui.ViewBase;
using Terminal.Gui.Views;

internal static class PcvrUiChecks
{
    static IEnumerable<View> All(View parent)
    {
        foreach(var view in parent.SubViews) { yield return view; foreach(var child in All(view)) yield return child; }
    }
    public static int Run(string directory)
    {
        Directory.CreateDirectory(directory);
        var initial=new ManagerSettings {Workplace=Path.GetFullPath(Path.Combine(directory,"work"))};
        initial.Actions[ManagerAction.BuildAndInstall]=new ActionOptions { Target=GameTarget.WindowsPcvr };
        initial.Actions[ManagerAction.LaunchPcvr]=new ActionOptions { Target=GameTarget.WindowsPcvr };
        initial.Actions[ManagerAction.LaunchRenderDebug]=new ActionOptions { Target=GameTarget.WindowsPcvr };
        var paths=PcvrPaths.From(initial);
        PcvrBuilds.Publish(paths.Install,PcvrBuildChecks.Package(directory,"ui-first"),"ui-first",paths,default);
        PcvrBuilds.Publish(paths.Install,PcvrBuildChecks.Package(directory,"ui-second"),"ui-second",paths,default);
        using var app=Application.Create().Init();
        using var ui=new ManagerUi(app,new SettingsStore(Path.Combine(directory,"settings")),initial,loadMusicOnOpen:false);
        ui.Initialize(); Exception? failure=null; var phase=0;
        CheckBox Prepare()=>All(ui.Window).OfType<CheckBox>().Single(c=>c.Text=="Install PC variant");
        Button Button(string name)=>All(ui.Window).OfType<Button>().Single(b=>b.Text==name);
        void Check(bool value,string message) { if(!value) throw new Exception(message); }
        app.AddTimeout(TimeSpan.FromMilliseconds(250),()=>
        {
            try
            {
                switch(phase++)
                {
                    case 0:
                        Check(!All(ui.Window).OfType<CheckBox>().Any(c=>c.Text.Contains("Convert and compress radio")),"Windows page contains Quest radio controls.");
                        var buildOnly=All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Build only"));
                        var shortcut=All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Create/update desktop"));
                        var renderDebug=All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Build renderer debug viewer"));
                        Check(shortcut.Enabled && shortcut.Value==CheckState.UnChecked,"Shortcut default is incorrect.");
                        Check(renderDebug.Value==CheckState.UnChecked,"Renderer debug viewer build option should default off.");
                        renderDebug.Value=CheckState.Checked;
                        buildOnly.Value=CheckState.Checked;
                        Check(!shortcut.Enabled,"Build-only did not disable shortcuts.");
                        buildOnly.Value=CheckState.UnChecked;
                        Check(!All(ui.Window).OfType<Button>().Single(b=>b.Text=="Original Xbox assets").Visible,"Separate Xbox action remains visible.");
                        Check(All(ui.Window).OfType<TextField>().Take(2).All(f=>!f.Enabled),"Unselected variant paths are enabled.");
                        Check(!All(ui.Window).OfType<CheckBox>().Any(c=>c.Text.StartsWith("Allow unverified US Xbox ISO")),"Unverified import is shown without selecting Xbox.");
                        Prepare().Value=CheckState.Checked;
                        All(ui.Window).OfType<CheckBox>().Single(c=>c.Text=="Install Original Xbox variant").Value=CheckState.Checked;
                        All(ui.Window).OfType<OptionSelector>().Single().Value=0;
                        break;
                    case 1:
                        Check(All(ui.Window).OfType<CheckBox>().Any(c=>c.Text.Contains("Convert and compress radio")),"Quest controls did not return after switching target.");
                        Check(All(ui.Window).OfType<TextField>().Take(2).All(f=>f.Enabled),"Selected variant paths did not become editable.");
                        var allowUnverified = All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Allow unverified US Xbox ISO"));
                        Check(allowUnverified.Value==CheckState.UnChecked, "Unverified import must be opt-in.");
                        allowUnverified.Value = CheckState.Checked;
                        All(ui.Window).OfType<TextField>().ElementAt(1).Text = "new.iso";
                        Check(allowUnverified.Value==CheckState.UnChecked, "Selecting another image must clear consent.");
                        All(ui.Window).OfType<OptionSelector>().Single().Value=1;
                        break;
                    case 2:
                        Check(Prepare().Value==CheckState.Checked,"Target switching lost unsaved PCVR options.");
                        Check(All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Build renderer debug viewer")).Value==CheckState.Checked,"Target switching lost unsaved renderer debug option.");
                        Check(All(ui.Window).OfType<CheckBox>().Single(c=>c.Text=="Install Original Xbox variant").Value==CheckState.Checked,"Both variant choices were not retained.");
                        Button("_Cancel").InvokeCommand(Command.Accept);
                        Check(Prepare().Value==CheckState.UnChecked,"Cancel did not discard PCVR option edits.");
                        Check(All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.StartsWith("Build renderer debug viewer")).Value==CheckState.UnChecked,"Cancel did not discard renderer debug option.");
                        File.WriteAllText(Path.Combine(directory,"pcvr-build.txt"),app.ToString());
                        Button("Launch PCVR").InvokeCommand(Command.Accept);
                        Check(All(ui.Window).OfType<TextField>().Count()==5,"Launch page lacks profile, dependencies or isolated PCVR directories.");
                        var versions=All(ui.Window).OfType<ListView>().Single();
                        Check(versions.Source?.Count==2 && versions.SelectedItem==0,"Current build was not selected.");
                        versions.SelectedItem=1;
                        var fields=All(ui.Window).OfType<TextField>().ToArray();
                        Check(fields[1].Text.EndsWith("ui-first") && fields[2].Text==paths.Data && fields[3].Text==paths.User,"Version selection did not populate launch paths.");
                        fields[2].Text=paths.Data+"-manual";
                        Check(versions.SelectedItem is null,"Manual path edit did not clear version selection.");
                        Button("Refresh versions").InvokeCommand(Command.Accept);
                        Check(All(ui.Window).OfType<ListView>().Single().SelectedItem is null && All(ui.Window).OfType<TextField>().ElementAt(2).Text.EndsWith("-manual"),"Refresh lost manual paths.");
                        Button("_Cancel").InvokeCommand(Command.Accept);
                        Check(ui.Window.MostFocused?.Text=="Launch PCVR","Launch Cancel did not return navigation focus.");
                        Button("PCVR diagnostics").InvokeCommand(Command.Accept);
                        File.WriteAllText(Path.Combine(directory,"pcvr-diagnostics.txt"),app.ToString());
                        Button("Mods").InvokeCommand(Command.Accept);
                        Check(All(ui.Window).OfType<OptionSelector>().Count()==2,"Mods lacks target selector.");
                        All(ui.Window).OfType<OptionSelector>().Single(s=>s.Labels?.Count==3).Value=1;
                        break;
                    case 3:
                        Check(All(ui.Window).OfType<TextField>().Count()==5,"PCVR Mods lacks dependencies, isolated directories and package field.");
                        File.WriteAllText(Path.Combine(directory,"pcvr-mods.txt"),app.ToString());
                        All(ui.Window).OfType<OptionSelector>().Single(s=>s.Labels?.Count==3).Value=2;
                        break;
                    case 4:
                        Check(All(ui.Window).OfType<TextField>().Count()==6,"Linux Mods lacks its separate directories/dependencies/OpenXR fields.");
                        All(ui.Window).OfType<TextField>().First().Text=Path.GetFullPath(Path.Combine(directory,"linux-app-draft"));
                        All(ui.Window).OfType<OptionSelector>().Single(s=>s.Labels?.Count==3).Value=1;
                        break;
                    case 5:
                        Check(All(ui.Window).OfType<TextField>().First().Text.Length==0,"Linux directory edits replaced Windows directories.");
                        All(ui.Window).OfType<OptionSelector>().Single(s=>s.Labels?.Count==3).Value=2;
                        break;
                    case 6:
                        Check(All(ui.Window).OfType<TextField>().First().Text==Path.GetFullPath(Path.Combine(directory,"linux-app-draft")),"Linux target switching lost its directory draft.");
                        File.WriteAllText(Path.Combine(directory,"linux-pcvr-mods.txt"),app.ToString());
                        All(ui.Window).OfType<OptionSelector>().Single(s=>s.Labels?.Count==3).Value=0;
                        break;
                    case 7:
                        Check(All(ui.Window).OfType<TextField>().Count()==1,"Quest Mods retained desktop directory fields.");
                        Button("Renderer debug viewer").InvokeCommand(Command.Accept);
                        Check(ManagerUi.LastPage>=(int)ManagerAction.LaunchRenderDebug,"Renderer viewer is outside the valid page range.");
                        Check(All(ui.Window).OfType<FrameView>().Any(v=>v.Title=="RENDERER DEBUG VIEWER"),"Renderer viewer page title is missing.");
                        Check(All(ui.Window).OfType<TextField>().Count()==7,"Renderer viewer lacks profile, scenario, output or launch path fields.");
                        Check(All(ui.Window).OfType<Label>().Any(v=>v.Text.Contains("No headset or OpenXR runtime required")),"Renderer viewer instructions are missing.");
                        Button("_Cancel").InvokeCommand(Command.Accept);
                        Check(ui.Window.MostFocused?.Text=="Renderer debug viewer","Renderer viewer Cancel did not return navigation focus.");
                        Button("Build and install").InvokeCommand(Command.Accept);
                        Button("Renderer debug viewer").InvokeCommand(Command.Accept);
                        Check(All(ui.Window).OfType<TextField>().Count()==7,"Reopening the renderer viewer page failed.");
                        Button("Release installers").InvokeCommand(Command.Accept);
                        Check(ManagerUi.LastPage>=(int)ManagerAction.CreateInstallers,"Release installers page is outside the valid page range.");
                        Check(All(ui.Window).OfType<FrameView>().Any(v=>v.Title=="CREATE RELEASE INSTALLERS"),"Release installers page title is missing.");
                        Check(All(ui.Window).OfType<CheckBox>().Any(c=>c.Text.Contains("Windows x64 installer")),"Windows installer checkbox is missing.");
                        var linuxRelease=All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.Contains("Linux x64 installer"));
                        if (OperatingSystem.IsWindows())
                        {
                            Check(linuxRelease.Value==CheckState.UnChecked,"Linux installer should default unchecked on Windows.");
                            linuxRelease.Value=CheckState.Checked;
                            break;
                        }
                        Button("_Cancel").InvokeCommand(Command.Accept);
                        Check(ui.Window.MostFocused?.Text=="Release installers","Release installers Cancel did not return navigation focus.");
                        File.WriteAllText(Path.Combine(directory,"release-installers.txt"),app.ToString());
                        app.RequestStop(); return false;
                    case 8:
                        Check(All(ui.Window).OfType<Label>().Any(l=>l.Text.Contains("WSL distribution")),"WSL distribution field did not appear when Linux installer was checked on Windows.");
                        Check(All(ui.Window).OfType<Label>().Any(l=>l.Text.Contains("WSL workplace")),"WSL workplace field did not appear when Linux installer was checked on Windows.");
                        File.WriteAllText(Path.Combine(directory,"release-installers.txt"),app.ToString());
                        Button("_Cancel").InvokeCommand(Command.Accept);
                        Check(ui.Window.MostFocused?.Text=="Release installers","Release installers Cancel did not return navigation focus.");
                        Check(All(ui.Window).OfType<CheckBox>().Single(c=>c.Text.Contains("Linux x64 installer")).Value==CheckState.UnChecked,"Release installers Cancel did not reset target toggle.");
                        app.RequestStop(); return false;
                }
            }
            catch(Exception error) { failure=error; app.RequestStop(); return false; }
            return true;
        });
        app.Run(ui.Window);
        Console.WriteLine(failure is null ? "PASS PCVR UI: target switching, draft preservation, Cancel, launch, diagnostics and renderer viewer navigation" : "FAIL PCVR UI: "+failure.Message);
        return failure is null ? 0 : 1;
    }
}
