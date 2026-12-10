unit AgentCellRoster;

{ One line per REFR under the targeted CELL, walking only that CELL's own child groups:
    ROSTER|<refrFormID>|<baseFormID>|<base MODL>|<posX> <posY> <posZ>|<rotX> <rotY> <rotZ>|<XSCL or ->
  AddMessage is the only output channel; the daemon returns those as result.messages.
  Keep this to symbols the automation script-policy ledger admits: Signature comparisons instead of
  element-type constants, two-argument IntToHex, and no external declarations. }

interface

implementation

var
  emitted: Integer;

procedure Emit(r: IInterface);
var
  base: IInterface;
  baseId, model, pos, rot, scale, line: string;
begin
  baseId := IntToHex(GetElementNativeValues(r, 'NAME'), 8);
  model := '';
  if baseId <> '' then begin
    base := RecordByFormID(FileByName('Skyrim.esm'), StrToInt64('$' + baseId), True);
    if Assigned(base) then
      model := GetElementEditValues(base, 'Model\MODL');
    if model = '' then
      model := GetElementEditValues(base, 'MODL');
  end;
  pos := GetElementEditValues(r, 'DATA\Position\X') + ' ' +
         GetElementEditValues(r, 'DATA\Position\Y') + ' ' +
         GetElementEditValues(r, 'DATA\Position\Z');
  rot := GetElementEditValues(r, 'DATA\Rotation\X') + ' ' +
         GetElementEditValues(r, 'DATA\Rotation\Y') + ' ' +
         GetElementEditValues(r, 'DATA\Rotation\Z');
  scale := GetElementEditValues(r, 'XSCL');
  line := 'ROSTER|' + IntToHex(GetLoadOrderFormID(r), 8) + '|' + baseId + '|' + model + '|' +
          pos + '|' + rot + '|' + scale;
  AddMessage(line);
  Inc(emitted);
end;

procedure Walk(e: IInterface; depth: Integer);
var
  i: Integer;
  c, g: IInterface;
begin
  if Signature(e) = 'REFR' then begin
    Emit(e);
    Exit;
  end;
  if depth > 4 then Exit;
  if Signature(e) = 'GRUP' then begin
    for i := 0 to ElementCount(e) - 1 do
      Walk(ElementByIndex(e, i), depth + 1);
    Exit;
  end;
  g := ChildGroup(e);
  if Assigned(g) then
    for i := 0 to ElementCount(g) - 1 do
      Walk(ElementByIndex(g, i), depth + 1);
end;

function Process(aeRecord: IInterface): Integer;
begin
  Result := 0;
  emitted := 0;
  AddMessage('ROSTER-BEGIN|' + Signature(aeRecord) + '|' + IntToHex(GetLoadOrderFormID(aeRecord), 8));
  Walk(aeRecord, 0);
  AddMessage('ROSTER-END|' + IntToStr(emitted));
end;

end.
