# RifleX Essentials

ชุดโปรแกรมพื้นฐานหลังลง Windows ใหม่ — C++ / WebView2, ไฟล์ .exe เดียว ไม่ต้องติดตั้ง แจกฟรี

## ทำอะไรได้บ้าง
- **เครื่องของฉัน** — สแกน CPU, GPU (VRAM จริง + เวอร์ชันไดรเวอร์ NVIDIA), RAM (DDR4/DDR5, ความเร็ว, แต่ละแถว), เมนบอร์ด + BIOS, Windows, SSD/HDD (NVMe/SATA)
- **ไดรเวอร์ & ฮาร์ดแวร์** — ตรวจว่ามี ASUS DriverHub, Armoury Crate, iCUE, NVIDIA App, AMD Adrenalin, Intel DSA, MSI Center, GIGABYTE CC, G HUB, Razer Synapse, SteelSeries GG ติดตั้งอยู่ไหม แล้วแนะนำตัวที่ตรงกับฮาร์ดแวร์ (เมนบอร์ด ASUS → DriverHub + Armoury Crate, การ์ดจอ NVIDIA → NVIDIA App ฯลฯ) ปุ่มดาวน์โหลดจะเปิดเว็บไซต์ทางการ
- **โปรแกรมพื้นฐาน** — โปรแกรม 41 ตัว 8 หมวด + ชุดสำเร็จรูป (จำเป็น / เกมเมอร์ / ทำงาน) ติดตั้งเงียบ ๆ ทีเดียวทั้งหมดผ่าน `winget` พร้อมคิวแสดงความคืบหน้า โปรแกรมที่มีอยู่แล้วจะขึ้นป้าย "ติดตั้งแล้ว"
- **เครื่องมือ** — Restore Point, Ultimate Performance, Game Mode, Dark Mode, แสดงนามสกุลไฟล์/ไฟล์ซ่อน, เมนูคลิกขวาแบบเดิม, ล้าง DNS/TEMP, อัปเดตทุกโปรแกรม + ทางลัดไปยังเครื่องมือของ Windows
- **ลง Windows ใหม่** — ปุ่ม *Backup Driver to Disk D* สำรองไดรเวอร์ (OEM) ทั้งหมดลง `D:\DriverBackup\<ชื่อเครื่อง>_<วันที่>` พร้อม `Restore-Drivers.bat` (เลือกไดรฟ์อื่นได้ถ้าไม่มี D:) และ **ลง Windows โดยไม่ใช้แฟลชไดรฟ์**: เลือกไฟล์ ISO → โปรแกรมเมานต์เป็นไดรฟ์เสมือนแล้วเปิด `setup.exe` ให้ (เลือก “ไม่เก็บอะไรเลย” ใน Windows Setup เพื่อลงสะอาด) — ปรับพาร์ทิชัน/ฟอร์แมตทั้งดิสก์เองไม่ได้
- **อัปเดตอัตโนมัติ** — ทุกครั้งที่เปิดโปรแกรมจะเช็ก GitHub Releases ถ้ามี tag ใหม่กว่าจะโหลด exe ใหม่ สลับไฟล์ แล้วเปิดตัวเองใหม่ให้ (ไม่มีเน็ต/โหลดพลาด = ใช้เวอร์ชันเดิมต่อ)
- **TOS & ทำลายตัวเอง** — ต้องติ๊กยอมรับ TOS + พิมพ์ `DELETE` + กดค้าง 2 วินาที แล้วโปรแกรมจะลบ exe, โฟลเดอร์ข้อมูล/แคช WebView2, คีย์ Registry, Prefetch, MuiCache, Compatibility Assistant, Recent และบรรทัดใน PowerShell history ที่มีคำว่า RifleXEssentials (ไม่ลบโปรแกรมที่ติดตั้งไปแล้ว)

## เปิดผ่าน PowerShell
แก้ `thetestfablab-creator` ใน `launch.ps1` แล้วออก release (push tag `v1.0.0`) จากนั้นผู้ใช้รัน:
```powershell
irm https://github.com/thetestfablab-creator/RifleXEssentials/releases/latest/download/launch.ps1 | iex
```
หรือดับเบิลคลิก `RifleXEssentials.exe` ได้เลย (Windows จะขอสิทธิ์ผู้ดูแลระบบ)

## Build
**GitHub Actions**: push ขึ้น GitHub → `.github/workflows/build.yml` จะ build ให้อัตโนมัติ (ไฟล์อยู่ใน Artifacts) ออกเวอร์ชันใหม่ด้วย:
```bash
git tag v1.1.0 && git push origin v1.1.0
```
workflow จะใส่เลขเวอร์ชันจาก tag ลงใน exe เอง (ไม่ต้องแก้โค้ด) แล้วสร้าง Release พร้อม `RifleXEssentials.exe` + `launch.ps1` + `SHA256SUMS.txt` — เครื่องที่ติดตั้งไว้แล้วจะอัปเดตเองเมื่อเปิดโปรแกรมครั้งถัดไป

**ในเครื่อง** (Visual Studio 2022 + CMake):
```powershell
nuget install Microsoft.Web.WebView2 -OutputDirectory packages -ExcludeVersion
cmake -S . -B build -A x64 -DAPP_VERSION=1.0.0
cmake --build build --config Release
# -> build\Release\RifleXEssentials.exe
```

## โครงสร้าง
```
src/main.cpp        หน้าต่าง Win32 + WebView2, สแกน WMI/Registry, winget queue, tools, self-destruct
src/app.rc.in       ฝัง ui/index.html + ไอคอน ลงใน exe
src/app.manifest    requireAdministrator, PerMonitorV2 DPI
ui/index.html       UI ทั้งหมด (เปิดในเบราว์เซอร์ได้ จะใช้ข้อมูลตัวอย่าง)
launch.ps1          ตัวเรียกผ่าน PowerShell
```

## หมายเหตุ
- ต้องมี WebView2 Runtime (Windows 11 มีอยู่แล้ว) และ winget (App Installer) — ถ้าไม่มี โปรแกรมจะบอกและพาไปหน้าดาวน์โหลด
- ฟอนต์ Sora / IBM Plex Sans Thai โหลดจาก Google Fonts ถ้าไม่มีเน็ตจะใช้ Segoe UI แทน
- exe ที่ไม่ได้เซ็น code signing อาจโดน SmartScreen เตือนตอนเปิดครั้งแรก
