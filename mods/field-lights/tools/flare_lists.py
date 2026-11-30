"""Select TTW service sites and human loadouts by their winning form records."""
import re

GUARDS = set("""TenpennyGuardFaction RegulatorFaction ReillysRangersFaction
VNCRMcCarranPatrollerFaction vNCRMilitaryTrooperDialogueFaction
vNCRMilitaryRangerDialogueFaction VFSGateGuardFaction""".split())
CARRIERS = set("""RaiderFaction SurpriseRaiderFaction FiendsFactionNV TalonCompany
CapitalBuildingTalonFaction WastelandScavengerFaction WastelandScavengerEnemyFaction
VMojaveMercenary JacobstownMercenaryFaction""".split())
SERVICE = re.compile(r'metro|station|tunnel|garage|workshop|checkpoint|pump station|\bmine\b|gold mine|mineint|mine0[12]|scrap yard', re.I)
EMERGENCY = re.compile(r'FireHoseBox(?:DC)?|VLootFireHoseBox(?:T[1-5](?:Abandoned|Used)|Gen\d+)|MetalBox01(?:Metro|Military)(?:DC)?|MetalBox02MilitaryNV|NVDLC04LootEmergencyKit0[12]|NVDLC04FireHoseBox(?:0[1-4])?', re.I)
TOOLS = re.compile(r'ToolboxContainer(?:Vault)?|ToolCabinet(?:Metal(?:Nipton)?)?|VLootToolsToolbox(?:AbandonedLow|Gen\d+)|(?:DLC04)?MetalBox01Factory(?:DC)?|MetalBox02FactoryNV|(?:DLC04|NVDLC04)(?:ToolboxContainer|ToolCabinetMetal)(?:0[1-4])?', re.I)
HUMAN = re.compile(r'(Caucasian|AfricanAmerican|Hispanic|Asian)(Old(?:Aged)?|Raider|Tribal)?', re.I)

def protected_cell(editor):
    return bool(re.search(r'test|dummy|playerhome|playerhouse|vault101',editor,re.I))

def classify(tag, editor, label, fields):
    if tag == b'FACT':
        if editor in GUARDS: return 0x853
        if editor in CARRIERS: return 0x854
    if tag == b'RACE' and HUMAN.fullmatch(editor): return 0x855
    if tag == b'CELL' and not protected_cell(editor):
        if SERVICE.search(editor + ' ' + label) or editor in {'SLNHPStationINT','GibsonScrapYardInterior','JuryStStation02'}: return 0x852
    if tag == b'CONT' and b'SCRI' not in fields:
        if EMERGENCY.fullmatch(editor): return 0x850
        if TOOLS.fullmatch(editor): return 0x851
