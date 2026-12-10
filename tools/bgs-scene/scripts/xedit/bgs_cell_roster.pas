unit BgsCellRoster;

{ One line per REFR under the targeted CELL:
    ROSTER|<refrFormID>|<baseFormID>|<base MODL>|<posX> <posY> <posZ>|<rotX> <rotY> <rotZ>|<XSCL or ->
  AddMessage is the only output channel; the daemon returns those as result.messages. }

procedure Walk(e: IInterface); forward;

procedure Emit(e: IInterface);
var
  base, x: IInterface;
  line, model, scale, pos, rot: string;
begin
  base := LinksTo(ElementBySignature(e, 'NAME'));
  if Assigned(base) then
    base := WinningOverride(base);
  model := '';
  if Assigned(base) then
    model := GetElementEditValues(base, 'MODL');
  pos := GetElementEditValues(e, 'DATA\Position\X') + ' ' +
         GetElementEditValues(e, 'DATA\Position\Y') + ' ' +
         GetElementEditValues(e, 'DATA\Position\Z');
  rot := GetElementEditValues(e, 'DATA\Rotation\X') + ' ' +
         GetElementEditValues(e, 'DATA\Rotation\Y') + ' ' +
         GetElementEditValues(e, 'DATA\Rotation\Z');
  x := ElementBySignature(e, 'XSCL');
  if Assigned(x) then
    scale := GetElementEditValues(e, 'XSCL')
  else
    scale := '-';
  line := 'ROSTER|' + IntToHex(GetLoadOrderFormID(e), 8) + '|' +
          IntToHex(GetLoadOrderFormID(base), 8) + '|' + model + '|' +
          pos + '|' + rot + '|' + scale;
  AddMessage(line);
end;

procedure WalkChildren(e: IInterface);
var
  i: Integer;
begin
  for i := 0 to ElementCount(e) - 1 do
    Walk(ElementByIndex(e, i));
end;

procedure Walk(e: IInterface);
var
  g: IInterface;
begin
  if ElementType(e) = etMainRecord then begin
    if Signature(e) = 'REFR' then
      Emit(e)
    else begin
      g := ChildGroup(e);
      if Assigned(g) then
        WalkChildren(g);
    end;
    Exit;
  end;
  WalkChildren(e);
end;

function Process(e: IInterface): Integer;
begin
  Result := 0;
  AddMessage('ROSTER-BEGIN|' + Signature(e) + '|' + IntToHex(GetLoadOrderFormID(e), 8));
  Walk(e);
  AddMessage('ROSTER-END');
end;

end.
