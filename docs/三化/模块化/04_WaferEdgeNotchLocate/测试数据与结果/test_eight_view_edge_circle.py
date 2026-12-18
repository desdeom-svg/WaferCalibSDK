"""Native eight-view contract, known geometry, and real-image replay."""
import ctypes as C
import hashlib,json,pathlib,re,sys,unittest
import cv2,numpy as np
from scipy.special import ndtr
from test_four_view_edge_circle import ROOT,lib,DLL

class Result(C.Structure):
    _fields_=[(k,C.c_double) for k in ['center_x_mm','center_y_mm','radius_mm','rms_residual_um','max_residual_um','notch_angle_deg']]

def invoke(images,stages,scale):
    call=lib.Wafer_FindEightViewEdgeCircle
    call.argtypes=[C.POINTER(C.POINTER(C.c_ubyte)),C.POINTER(C.c_double),C.c_int,C.c_int,C.c_double,C.POINTER(Result)]
    call.restype=C.c_int
    arrays=[np.ascontiguousarray(a,np.uint8) for a in images]
    ptrs=(C.POINTER(C.c_ubyte)*8)(*[a.ctypes.data_as(C.POINTER(C.c_ubyte)) for a in arrays])
    xy=(C.c_double*16)(*np.asarray(stages).ravel());r=Result()
    code=call(ptrs,xy,arrays[0].shape[1],arrays[0].shape[0],scale,C.byref(r))
    return code,{k:getattr(r,k) for k,_ in Result._fields_}

def synthetic(angle=-.41,notch=True):
    center=np.array([-1.03,83.60]);radius=150.;scale=.01;n=1024
    normals=np.array([[1,1],[1,-1],[-1,1],[-1,-1],[1,0],[-1,0],[0,1],[0,-1]],float)
    normals/=np.linalg.norm(normals,axis=1)[:,None];stages=center+normals*radius
    v,u=np.mgrid[:n,:n];images=[]
    for stage in stages:
        x=stage[0]+(u-n/2)*scale-center[0];y=stage[1]-(v-n/2)*scale-center[1]
        theta=np.degrees(np.arctan2(x,-y));d=(theta-angle+180)%360-180
        dent=1.1*np.exp(-(d/.5)**2) if notch else 0
        a=3+70*ndtr((radius-dent-np.hypot(x,y))/.003)
        images.append(np.rint(a).astype(np.uint8))
    return images,stages,center,radius

class Tests(unittest.TestCase):
    def test_export(self):
        self.assertTrue(hasattr(lib,'Wafer_FindEightViewEdgeCircle'),'missing eight-view DLL export')
        self.assertEqual(C.sizeof(Result),48)

    def test_known_notch_and_readonly(self):
        for angle in [-.41,.41]:
            images,stages,c,r=synthetic(angle)
            before=[hashlib.sha256(a.tobytes()).digest() for a in images]
            code,out=invoke(images,stages,10.)
            self.assertEqual(code,0,out)
            self.assertLess(np.linalg.norm(np.array([out['center_x_mm'],out['center_y_mm']])-c),.004)
            self.assertLess(abs(out['radius_mm']-r),.04)
            self.assertLess(abs(out['notch_angle_deg']-angle),.01)
            self.assertEqual(before,[hashlib.sha256(a.tobytes()).digest() for a in images])

    def test_no_notch_and_invalid(self):
        images,stages,c,r=synthetic(notch=False)
        code,out=invoke(images,stages,10.)
        self.assertEqual(code,0,out);self.assertTrue(np.isnan(out['notch_angle_deg']))
        for scale in [0,float('nan')]:
            code,out=invoke(images,stages,scale)
            self.assertEqual(code,1);self.assertTrue(all(np.isnan(v) for v in out.values()))
        bad=stages.copy();bad[7,1]=float('nan')
        code,out=invoke(images,bad,10.);self.assertEqual(code,1)
        bad=stages.copy();bad[[4,5]]=bad[[5,4]]
        self.assertEqual(invoke(images,bad,10.)[0],1)
        blank=[np.zeros_like(images[0]) for _ in range(8)]
        code,out=invoke(blank,stages,10.);self.assertEqual(code,4)
        self.assertTrue(all(np.isnan(v) for v in out.values()))

    def test_eighth_view_contributes(self):
        images,stages,c,r=synthetic(notch=False)
        code,base=invoke(images,stages,10.);self.assertEqual(code,0)
        changed=stages.copy();changed[7,1]+=.05
        code,out=invoke(images,changed,10.)
        self.assertEqual(code,0,out)
        self.assertGreater(abs(out['center_y_mm']-base['center_y_mm']),.005)

    def test_extreme_production_conditions(self):
        center=np.array([-1.03,83.60]);radius=150.;scale=.01;n=1024;angle=-0.41
        normals=np.array([[1,1],[1,-1],[-1,1],[-1,-1],[1,0],[-1,0],[0,1],[0,-1]],float)
        normals/=np.linalg.norm(normals,axis=1)[:,None];stages=center+normals*radius
        v,u=np.mgrid[:n,:n];rng=np.random.default_rng(123)
        dist_list=[]
        for stage in stages:
            x=stage[0]+(u-n/2)*scale-center[0];y=stage[1]-(v-n/2)*scale-center[1]
            theta=np.degrees(np.arctan2(x,-y));d=(theta-angle+180)%360-180
            dent=1.1*np.exp(-(d/.5)**2)
            dist_list.append(radius-dent-np.hypot(x,y))

        # 1. 亮场背光反转 (白背景235 + 黑晶圆25, 纯负极性)
        inv_imgs=[np.rint(np.clip(235-210*ndtr(di/.003),0,255)).astype(np.uint8) for di in dist_list]
        code,out=invoke(inv_imgs,stages,10.)
        self.assertEqual(code,0,out)
        self.assertLess(np.linalg.norm([out['center_x_mm']-center[0],out['center_y_mm']-center[1]]),.005)
        self.assertLess(abs(out['notch_angle_deg']-angle),.02)

        # 2. 严重过曝 (白台面255 + 暗倒角125 + 白晶圆255)
        overexp_imgs=[np.rint(np.clip(255-130*np.exp(-((di+0.15)/0.08)**2),0,255)).astype(np.uint8) for di in dist_list]
        code,out=invoke(overexp_imgs,stages,10.)
        self.assertEqual(code,0,out)
        self.assertLess(np.linalg.norm([out['center_x_mm']-center[0],out['center_y_mm']-center[1]]),.005)
        self.assertLess(abs(out['notch_angle_deg']-angle),.02)

        # 3. 强光照渐变 + 弱对比度 + 高斯噪声
        grad_imgs=[np.rint(np.clip(30+140*(u/n)+18*ndtr(di/.003)+rng.normal(0,1.8,(n,n)),0,255)).astype(np.uint8) for di in dist_list]
        code,out=invoke(grad_imgs,stages,10.)
        self.assertEqual(code,0,out)
        self.assertLess(np.linalg.norm([out['center_x_mm']-center[0],out['center_y_mm']-center[1]]),.006)
        self.assertLess(abs(out['notch_angle_deg']-angle),.03)

        # 4. 单视野 40% 大面积遮挡 (V0 局部全黑遮挡)
        occ_imgs=[np.rint(3+70*ndtr(di/.003)).astype(np.uint8) for di in dist_list]
        occ_imgs[0][300:700,300:700]=0
        code,out=invoke(occ_imgs,stages,10.)
        self.assertEqual(code,0,out)
        self.assertLess(np.linalg.norm([out['center_x_mm']-center[0],out['center_y_mm']-center[1]]),.005)

        # 5. 全白过曝图 / 纯高斯随机噪声图（必须拒绝，绝不误检）
        white_imgs=[np.full((n,n),255,np.uint8) for _ in range(8)]
        code,out=invoke(white_imgs,stages,10.)
        self.assertEqual(code,4)
        self.assertTrue(all(np.isnan(v) for v in out.values()))

        noise_imgs=[np.rint(np.clip(rng.normal(128,12,(n,n)),0,255)).astype(np.uint8) for _ in range(8)]
        code,out=invoke(noise_imgs,stages,10.)
        self.assertIn(code,(4,5))
        self.assertTrue(all(np.isnan(v) for v in out.values()))

def replay():
    records=[]
    test_folders = [
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage-11.19'), 1.8),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage_8'), 1.8),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage1_8'), 1.8),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage_1.5X_8'), 3.0),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage_1.5X_thick_8'), 3.0),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage_2.5X_8'), 1.8),
        (pathlib.Path(r'D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage_2.5X_thick_8'), 1.8),
        (pathlib.Path(r'D:\images\谷神星\标准化\EdgeImage'), 1.8),
    ]
    for folder, scale in test_folders:
        files = [None] * 8
        stages = [None] * 8
        for f in folder.glob('*.*'):
            if f.suffix.lower() not in ['.bmp', '.jpg']: continue
            m = re.match(r'^(\d+)_([-\d\.]+)_([-\d\.]+?)(?:[\s\(].*|\.(?:bmp|jpg))$', f.name)
            if m:
                idx = int(m.group(1))
                files[idx] = f
                stages[idx] = [float(m.group(2)), float(m.group(3))]
        assert all(f is not None for f in files), f"Missing images in {folder}"
        images = [cv2.imdecode(np.fromfile(f, np.uint8), 0) for f in files]
        code, out = invoke(images, stages, scale)
        assert code == 0 and np.isfinite(out['notch_angle_deg']), (str(folder), code, out)
        records.append({
            'folder': str(folder),
            'pixel_size_um': scale,
            'return_code': code,
            'result': out,
            'files': [{'path': str(f), 'sha256': hashlib.sha256(f.read_bytes()).hexdigest()} for f in files]
        })
    output = ROOT / 'output/EightViewEdgeCircle'
    output.mkdir(exist_ok=True, parents=True)
    (output / 'dll_replay.json').write_text(
        json.dumps({'dll': str(DLL), 'dll_sha256': hashlib.sha256(DLL.read_bytes()).hexdigest(), 'records': records}, ensure_ascii=False, indent=2),
        encoding='utf-8'
    )
    for r in records:
        print(f"PASS: {r['folder']} -> {r['result']}")

if __name__=='__main__':
    if '--replay' in sys.argv:replay()
    else:unittest.main()
