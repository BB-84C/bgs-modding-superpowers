import { describe, expect, it } from "vitest";
import { resolveSelection } from "../../src/targets.js";
const client = "D:\\bgs tools\\xedit-client.ps1";
const stale = {
  BGS_XEDIT_CLIENT_SCRIPT: client,
  BGS_MO2_ROOT: "D:\\Old MO2",
  BGS_MO2_PROFILE: "Old Profile",
  BGS_XEDIT_LAUNCHER_PATH: "D:\\Old MO2\\SF1Edit64.exe",
  BGS_XEDIT_GAME_MODE: "Starfield",
  BGS_XEDIT_DATA_PATH: "D:\\Old Game\\Data",
  BGS_XEDIT_PLUGINS_FILE: "D:\\old profile\\plugins.txt",
};
const stock = { launchMode:"stock-read-only" as const, gameMode:"SkyrimSE", launcherPath:"D:\\one tool\\xEdit.exe", dataPath:"C:\\Skyrim Special Edition\\Data", pluginsFile:"C:\\Profiles with spaces\\plugins.txt" };

describe("one xedit server, explicit target boundaries", () => {
  it("does not mix stale launcher, profile, Data or roster with a new root", () => {
    expect(resolveSelection({moRoot:"B:\\New MO2",gameMode:"Fallout4",dataPath:"B:\\New Game\\Data"}, stale, client)).toMatchObject({
      launchMode:"mo2",launcherPath:"B:\\New MO2\\tools\\xEdit\\xEdit.exe",moProfile:"Default",pluginsFile:undefined,
    });
  });
  it("preserves configured defaults only when no explicit target was chosen", () => {
    expect(resolveSelection({}, stale,client)).toMatchObject({gameMode:"Starfield",moProfile:"Old Profile",dataPath:stale.BGS_XEDIT_DATA_PATH});
    expect(resolveSelection({gameMode:"Fallout4"},stale,client)).toHaveProperty("error");
    expect(resolveSelection({}, {...stale,BGS_XEDIT_REQUIRE_EXPLICIT_TARGET:"1"},client)).toHaveProperty("error");
  });
  it("uses the host's shared xEdit for an explicit MO2 target with no launcher override", () => {
    const target = { moRoot:"B:\\New MO2", gameMode:"Fallout4", dataPath:"B:\\New Game\\Data", moProfile:"QA" };
    const shared = "D:\\one tool\\xEdit.exe";
    const env = { ...stale, BGS_XEDIT_STOCK_EXECUTABLE: shared };
    expect(resolveSelection(target,env,client)).toMatchObject({ ...target, launcherPath:shared });
    expect(resolveSelection({ ...target, launcherPath:"B:\\Explicit\\FO4Edit64.exe" },env,client))
      .toMatchObject({ launcherPath:"B:\\Explicit\\FO4Edit64.exe" });
    expect(resolveSelection({},env,client)).toMatchObject({launcherPath:shared});
  });

  it("keeps Stock paths including spaces independent of a running foreign MO2", () => {
    expect(resolveSelection(stock,stale,client)).toMatchObject({...stock,moRoot:undefined,iKnowWhatImDoing:false});
    for (const bad of [{moRoot:"D:\\Old MO2"},{moProfile:"Default"},{iKnowWhatImDoing:true},{starfieldRedPill:true},{pluginsFile:undefined},{dataPath:"relative\\Data"}]) {
      expect(resolveSelection({...stock,...bad},stale,client)).toHaveProperty("error");
    }
  });
});
