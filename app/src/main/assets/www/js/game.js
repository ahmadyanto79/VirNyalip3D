(function () {
  'use strict';

  var LANE_X = [-5.7, -1.9, 1.9, 5.7];
  var ROAD_HALF_W = 8.0;
  var SEG_LEN = 32.0;
  var NUM_SEGS = 13;
  var NUM_RAINDROPS = 420;

  var canvas = document.getElementById('gl-canvas');
  var elSpeed = document.getElementById('hud-speed');
  var elGear = document.getElementById('hud-gear');
  var elNitro = document.getElementById('hud-nitro-fill');
  var elScore = document.getElementById('hud-score');
  var elBest = document.getElementById('hud-best');
  var elTimeBadge = document.getElementById('hud-time-badge');
  var elWeatherBadge = document.getElementById('hud-weather-badge');
  var elComboToast = document.getElementById('combo-toast');
  var elComboValue = document.getElementById('combo-value');
  var elSpeedlines = document.getElementById('speedlines');
  var elRainLens = document.getElementById('rain-lens');
  var elLightning = document.getElementById('lightning-overlay');
  var elGameOver = document.getElementById('gameover-overlay');
  var elGoScore = document.getElementById('go-score');
  var elGoBest = document.getElementById('go-best');
  var elGoOvertakes = document.getElementById('go-overtakes');

  // ===================== RENDERER (ULTRA HD ACES + SHADOWS) =====================
  var renderer = new THREE.WebGLRenderer({
    canvas: canvas,
    antialias: true,
    powerPreference: 'high-performance'
  });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  renderer.setSize(window.innerWidth, window.innerHeight, false);
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  renderer.toneMapping = THREE.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.12;
  if ('outputColorSpace' in renderer && THREE.SRGBColorSpace) {
    renderer.outputColorSpace = THREE.SRGBColorSpace;
  } else {
    renderer.outputEncoding = THREE.sRGBEncoding;
  }

  var scene = new THREE.Scene();
  scene.fog = new THREE.FogExp2(0xc4d4e6, 0.0036);

  var camera = new THREE.PerspectiveCamera(60, window.innerWidth / window.innerHeight, 0.3, 460);

  // Build Ultra-HD PBR Textures & Environment Reflections
  var tex = window.VirTextures.createAll(renderer);
  scene.environment = tex.envMap;

  // ===================== DYNAMIC SKY DOME SHADER =====================
  var skyUniforms = {
    uNight: { value: 0 },
    uSunset: { value: 0 },
    uCloud: { value: 0 },
    uLightning: { value: 0 },
    uTime: { value: 0 }
  };
  var skyMat = new THREE.ShaderMaterial({
    side: THREE.BackSide,
    depthWrite: false,
    uniforms: skyUniforms,
    vertexShader: [
      'varying vec3 vDir;',
      'void main() {',
      '  vDir = normalize(position);',
      '  gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);',
      '}'
    ].join('\n'),
    fragmentShader: [
      'varying vec3 vDir;',
      'uniform float uNight;',
      'uniform float uSunset;',
      'uniform float uCloud;',
      'uniform float uLightning;',
      'uniform float uTime;',
      'float hash21(vec2 p){ p=fract(p*vec2(123.34,456.21)); p+=dot(p,p+45.32); return fract(p.x*p.y); }',
      'void main(){',
      '  vec3 d = normalize(vDir);',
      '  float h = clamp(d.y, 0.0, 1.0);',
      '  vec3 daySky = mix(vec3(0.84,0.89,0.95), mix(vec3(0.32,0.62,0.92), vec3(0.08,0.24,0.58), smoothstep(0.25,0.85,h)), smoothstep(0.0,0.35,h));',
      '  vec3 sunSky = mix(vec3(0.98,0.44,0.20), mix(vec3(0.60,0.28,0.46), vec3(0.12,0.14,0.36), smoothstep(0.25,0.85,h)), smoothstep(0.0,0.35,h));',
      '  vec3 ngtSky = mix(vec3(0.07,0.10,0.20), mix(vec3(0.02,0.04,0.12), vec3(0.008,0.015,0.05), smoothstep(0.25,0.85,h)), smoothstep(0.0,0.35,h));',
      '  vec3 col = mix(mix(daySky, sunSky, uSunset), ngtSky, uNight);',
      '  float clearSky = 1.0 - uCloud * 0.90;',
      '  vec3 sunDir = normalize(vec3(0.45, mix(0.36, 0.09, uSunset), -0.82));',
      '  float sd = max(dot(d, sunDir), 0.0);',
      '  float sunVis = (1.0 - uNight) * clearSky;',
      '  col += mix(vec3(1.0,0.86,0.58), vec3(1.0,0.46,0.20), uSunset) * pow(sd, 24.0) * 0.85 * sunVis;',
      '  col += vec3(1.0,0.97,0.90) * smoothstep(0.9965, 0.9988, sd) * 1.4 * sunVis;',
      '  vec3 moonDir = normalize(vec3(-0.38, 0.42, -0.82));',
      '  float md = max(dot(d, moonDir), 0.0);',
      '  float moonVis = uNight * clearSky;',
      '  col += vec3(0.45,0.62,0.92) * pow(md, 48.0) * 0.45 * moonVis;',
      '  col += vec3(0.95,0.97,1.0) * smoothstep(0.9978, 0.9992, md) * 1.3 * moonVis;',
      '  if (d.y > 0.08 && moonVis > 0.05) {',
      '    vec2 sg = floor(d.xz / (d.y + 0.25) * 48.0);',
      '    float st = hash21(sg);',
      '    if (st > 0.986) {',
      '      float tw = 0.65 + 0.35 * sin(uTime * 3.5 + st * 90.0);',
      '      col += vec3(0.88,0.93,1.0) * tw * smoothstep(0.08,0.30,d.y) * moonVis;',
      '    }',
      '  }',
      '  float clA = sin(d.x * 7.0 + uTime * 0.08) * cos(d.z * 5.0 - uTime * 0.05) * 0.5 + 0.5;',
      '  float clB = sin(d.x * 15.0 - uTime * 0.12 + 2.0) * cos(d.y * 12.0) * 0.5 + 0.5;',
      '  float cl = clA * 0.65 + clB * 0.35;',
      '  vec3 fairCl = mix(vec3(0.96,0.97,0.99), vec3(0.98,0.64,0.42), uSunset);',
      '  col = mix(col, fairCl, cl * 0.20 * smoothstep(0.04,0.28,h) * (1.0 - uNight) * (1.0 - uCloud));',
      '  vec3 stormCl = mix(vec3(0.32,0.36,0.44), vec3(0.04,0.06,0.10), uNight);',
      '  col = mix(col, stormCl * (0.76 + 0.38 * cl), uCloud * 0.88 * smoothstep(-0.05,0.18,h));',
      '  col += vec3(0.75,0.85,1.0) * uLightning * (0.55 + 0.45 * cl);',
      '  gl_FragColor = vec4(col, 1.0);',
      '}'
    ].join('\n')
  });
  var skyDome = new THREE.Mesh(new THREE.SphereGeometry(390, 28, 18), skyMat);
  scene.add(skyDome);

  // ===================== LIGHTING RIG =====================
  var hemiLight = new THREE.HemisphereLight(0x8bc2ff, 0x363a42, 0.85);
  scene.add(hemiLight);

  var sunLight = new THREE.DirectionalLight(0xfff1dc, 1.75);
  sunLight.position.set(28, 42, -32);
  sunLight.castShadow = true;
  sunLight.shadow.mapSize.set(1024, 1024);
  sunLight.shadow.camera.near = 5;
  sunLight.shadow.camera.far = 140;
  sunLight.shadow.camera.left = -26;
  sunLight.shadow.camera.right = 26;
  sunLight.shadow.camera.top = 48;
  sunLight.shadow.camera.bottom = -24;
  sunLight.shadow.bias = -0.0006;
  scene.add(sunLight);
  scene.add(sunLight.target);

  // Dynamic Headlight Illumination PointLight ahead of player car
  var headlightPool = new THREE.PointLight(0xfff4d4, 0, 56, 1.5);
  scene.add(headlightPool);

  // ===================== SHARED PBR MATERIALS =====================
  var matAsphalt = new THREE.MeshPhysicalMaterial({
    map: tex.asphalt.map,
    bumpMap: tex.asphalt.bumpMap,
    bumpScale: 0.045,
    roughnessMap: tex.asphalt.roughnessMap,
    roughness: 0.82,
    metalness: 0.06,
    clearcoat: 0.04,
    clearcoatRoughness: 0.35,
    emissive: new THREE.Color(0xfff0cc),
    emissiveMap: tex.asphalt.emissiveMap,
    emissiveIntensity: 0.25
  });

  var matConcrete = new THREE.MeshStandardMaterial({
    map: tex.concrete.map,
    bumpMap: tex.concrete.bumpMap,
    bumpScale: 0.05,
    roughness: 0.86,
    metalness: 0.05
  });

  var matDarkSteel = new THREE.MeshStandardMaterial({
    color: 0x262d38,
    roughness: 0.42,
    metalness: 0.78
  });

  var matGuardrail = new THREE.MeshStandardMaterial({
    color: 0xbac4d0,
    roughness: 0.30,
    metalness: 0.82
  });

  var matLampGlow = new THREE.MeshStandardMaterial({
    color: 0xfff3d4,
    emissive: new THREE.Color(0xffd282),
    emissiveIntensity: 0.4,
    roughness: 0.2
  });

  var matBuildingStyles = tex.buildings.map(function (b) {
    return new THREE.MeshStandardMaterial({
      map: b.map,
      emissive: new THREE.Color(0xffe6ba),
      emissiveMap: b.emissiveMap,
      emissiveIntensity: 0.14,
      roughnessMap: b.roughnessMap,
      roughness: 0.55,
      metalness: 0.35,
      envMapIntensity: 1.25
    });
  });

  var matBillboards = tex.billboards.map(function (bTex) {
    return new THREE.MeshStandardMaterial({
      map: bTex,
      emissive: new THREE.Color(0xffffff),
      emissiveMap: bTex,
      emissiveIntensity: 0.48,
      roughness: 0.24,
      metalness: 0.08
    });
  });

  var matRoadSigns = tex.roadSigns.map(function (sTex) {
    return new THREE.MeshStandardMaterial({
      map: sTex,
      emissive: new THREE.Color(0xffffff),
      emissiveMap: sTex,
      emissiveIntensity: 0.32,
      roughness: 0.30,
      metalness: 0.12
    });
  });

  var matTrunk = new THREE.MeshStandardMaterial({ color: 0x4d3a2c, roughness: 0.92 });
  var matLeaf = new THREE.MeshStandardMaterial({ color: 0x245e32, roughness: 0.78 });
  var matGlassDark = new THREE.MeshPhysicalMaterial({
    color: 0x0a1322,
    roughness: 0.08,
    metalness: 0.25,
    clearcoat: 1.0,
    clearcoatRoughness: 0.06,
    envMapIntensity: 1.6
  });
  var matTire = new THREE.MeshStandardMaterial({ color: 0x15171c, roughness: 0.86, metalness: 0.05 });
  var matRim = new THREE.MeshStandardMaterial({ color: 0xd4deeb, roughness: 0.18, metalness: 0.92 });
  var matBeacon = new THREE.MeshBasicMaterial({ color: 0xff2222 });
  var matRoofTrimCyan = new THREE.MeshBasicMaterial({ color: 0x36e6ff });
  var matRoofTrimGold = new THREE.MeshBasicMaterial({ color: 0xffd264 });

  // ===================== CONTINUOUS HIGHWAY & DOUBLE ELEVATED FLYOVERS =====================
  // Ground boulevard base
  var groundPlane = new THREE.Mesh(
    new THREE.PlaneGeometry(260, 440),
    new THREE.MeshStandardMaterial({ color: 0x30353b, roughness: 0.95 })
  );
  groundPlane.rotation.x = -Math.PI / 2;
  groundPlane.position.set(0, -0.06, -170);
  scene.add(groundPlane);

  // Main 4-Lane Ultra-HD Asphalt Road
  var mainRoad = new THREE.Mesh(new THREE.PlaneGeometry(16.0, 420), matAsphalt);
  mainRoad.rotation.x = -Math.PI / 2;
  mainRoad.position.set(0, 0.0, -165);
  mainRoad.receiveShadow = true;
  scene.add(mainRoad);

  // Concrete Jersey Barriers, Guardrails & Sidewalks
  [-1, 1].forEach(function (side) {
    var barrier = new THREE.Mesh(new THREE.BoxGeometry(0.85, 0.85, 420), matConcrete);
    barrier.position.set(side * 8.5, 0.42, -165);
    barrier.receiveShadow = true;
    scene.add(barrier);

    var rail = new THREE.Mesh(new THREE.BoxGeometry(0.10, 0.20, 420), matGuardrail);
    rail.position.set(side * 8.05, 0.62, -165);
    scene.add(rail);

    var walk = new THREE.Mesh(new THREE.BoxGeometry(5.6, 0.28, 420), matConcrete);
    walk.position.set(side * 11.7, 0.14, -165);
    walk.receiveShadow = true;
    scene.add(walk);
  });

  // Left Continuous Elevated Flyover ("Jalan Layang Sepanjang Jalan")
  var FLY_L_X = -13.2, FLY_L_Y = 9.0;
  var flyLDeck = new THREE.Mesh(new THREE.BoxGeometry(11.4, 0.95, 420), matConcrete);
  flyLDeck.position.set(FLY_L_X, FLY_L_Y, -165);
  flyLDeck.castShadow = true;
  flyLDeck.receiveShadow = true;
  scene.add(flyLDeck);

  var flyLAsphalt = new THREE.Mesh(new THREE.PlaneGeometry(10.2, 420), matAsphalt);
  flyLAsphalt.rotation.x = -Math.PI / 2;
  flyLAsphalt.position.set(FLY_L_X, FLY_L_Y + 0.49, -165);
  scene.add(flyLAsphalt);

  [-5.3, 5.3].forEach(function (ox) {
    var para = new THREE.Mesh(new THREE.BoxGeometry(0.55, 1.15, 420), matConcrete);
    para.position.set(FLY_L_X + ox, FLY_L_Y + 1.0, -165);
    scene.add(para);
  });

  // Right Continuous Higher Elevated Toll Flyover
  var FLY_R_X = 16.0, FLY_R_Y = 12.2;
  var flyRDeck = new THREE.Mesh(new THREE.BoxGeometry(10.0, 0.95, 420), matConcrete);
  flyRDeck.position.set(FLY_R_X, FLY_R_Y, -165);
  scene.add(flyRDeck);

  var flyRPara = new THREE.Mesh(new THREE.BoxGeometry(0.55, 1.15, 420), matConcrete);
  flyRPara.position.set(FLY_R_X - 4.7, FLY_R_Y + 1.0, -165);
  scene.add(flyRPara);

  // ===================== HD BILLBOARD 3D STRUCTURE BUILDER =====================
  function createBillboardMesh(bw, bh, poleHeight, matIdx) {
    var g = new THREE.Group();
    if (poleHeight > 0.1) {
      var pole = new THREE.Mesh(new THREE.CylinderGeometry(0.32, 0.40, poleHeight, 12), matDarkSteel);
      pole.position.set(0, -bh * 0.5 - poleHeight * 0.5, -0.35);
      pole.castShadow = true;
      g.add(pole);

      var base = new THREE.Mesh(new THREE.BoxGeometry(1.5, 0.85, 1.5), matConcrete);
      base.position.set(0, -bh * 0.5 - poleHeight + 0.42, -0.35);
      g.add(base);
    }

    var frame = new THREE.Mesh(new THREE.BoxGeometry(bw + 0.42, bh + 0.42, 0.34), matDarkSteel);
    frame.position.set(0, 0, -0.18);
    frame.castShadow = true;
    g.add(frame);

    // Top LED floodlight arms
    [-0.30, 0.30].forEach(function (frac) {
      var arm = new THREE.Mesh(new THREE.BoxGeometry(0.12, 0.10, 0.72), matDarkSteel);
      arm.position.set(bw * frac, bh * 0.5 + 0.22, 0.25);
      g.add(arm);
      var lamp = new THREE.Mesh(new THREE.BoxGeometry(0.50, 0.12, 0.20), matLampGlow);
      lamp.position.set(bw * frac, bh * 0.5 + 0.18, 0.58);
      g.add(lamp);
    });

    var screen = new THREE.Mesh(new THREE.PlaneGeometry(bw, bh), matBillboards[matIdx % matBillboards.length]);
    screen.position.set(0, 0, 0.01);
    g.add(screen);
    g.userData.screen = screen;
    return g;
  }

  // ===================== POOLED METROPOLITAN WORLD SEGMENTS =====================
  var segments = [];
  var swayingTrees = [];
  var blinkingBeacons = [];
  var roofTrims = [];

  function buildWorldSegment(segIdx) {
    var grp = new THREE.Group();

    // Left & Right Flyover T-Pillars
    var pilL = new THREE.Mesh(new THREE.BoxGeometry(2.2, FLY_L_Y, 2.3), matConcrete);
    pilL.position.set(FLY_L_X, FLY_L_Y * 0.5, 0);
    pilL.castShadow = true;
    grp.add(pilL);
    var capL = new THREE.Mesh(new THREE.BoxGeometry(9.0, 1.15, 2.5), matConcrete);
    capL.position.set(FLY_L_X, FLY_L_Y - 0.85, 0);
    grp.add(capL);

    var pilR = new THREE.Mesh(new THREE.BoxGeometry(2.1, FLY_R_Y, 2.2), matConcrete);
    pilR.position.set(FLY_R_X, FLY_R_Y * 0.5, 0);
    grp.add(pilR);
    var capR = new THREE.Mesh(new THREE.BoxGeometry(8.0, 1.10, 2.4), matConcrete);
    capR.position.set(FLY_R_X, FLY_R_Y - 0.85, 0);
    grp.add(capR);

    // Highway Streetlamp (right shoulder) + Under-flyover LED
    var lPole = new THREE.Mesh(new THREE.CylinderGeometry(0.10, 0.13, 7.6, 8), matDarkSteel);
    lPole.position.set(8.85, 3.8, 0);
    grp.add(lPole);
    var lArm = new THREE.Mesh(new THREE.BoxGeometry(2.1, 0.14, 0.14), matDarkSteel);
    lArm.position.set(7.9, 7.55, 0);
    grp.add(lArm);
    var lBulb = new THREE.Mesh(new THREE.BoxGeometry(0.82, 0.14, 0.30), matLampGlow);
    lBulb.position.set(7.05, 7.42, 0);
    grp.add(lBulb);

    var underLed = new THREE.Mesh(new THREE.BoxGeometry(0.90, 0.12, 0.35), matLampGlow);
    underLed.position.set(FLY_L_X + 4.9, FLY_L_Y - 0.52, 0);
    grp.add(underLed);

    // Roadside Tropical Swaying Trees
    [-10.2, 10.6].forEach(function (tx, ti) {
      var tree = new THREE.Group();
      tree.position.set(tx, 0.25, ti === 0 ? -9 : 8);
      var trunk = new THREE.Mesh(new THREE.CylinderGeometry(0.18, 0.28, 3.0, 7), matTrunk);
      trunk.position.y = 1.5;
      tree.add(trunk);
      var crown = new THREE.Group();
      crown.position.y = 3.2;
      var c1 = new THREE.Mesh(new THREE.DodecahedronGeometry(1.55, 1), matLeaf);
      var c2 = new THREE.Mesh(new THREE.DodecahedronGeometry(1.15, 1), matLeaf);
      c2.position.set(0.7, 0.55, 0.3);
      var c3 = new THREE.Mesh(new THREE.DodecahedronGeometry(1.05, 1), matLeaf);
      c3.position.set(-0.65, 0.4, -0.35);
      crown.add(c1, c2, c3);
      tree.add(crown);
      grp.add(tree);
      swayingTrees.push({ crown: crown, phase: segIdx * 1.7 + ti * 3.1 });
    });

    // ---- HD LED BILLBOARDS ON EVERY SEGMENT ----
    // Right roadside giant monopole HD LED billboard
    var bbR = createBillboardMesh(6.8, 3.4, 3.8, segIdx % 6);
    bbR.position.set(12.2, 5.5, -14);
    bbR.rotation.y = -0.26;
    grp.add(bbR);

    // Left elevated flyover-edge HD LED billboard
    var bbL = createBillboardMesh(6.8, 3.4, 0.0, (segIdx + 3) % 6);
    bbL.position.set(FLY_L_X + 2.2, FLY_L_Y + 3.4, -6);
    bbL.rotation.y = 0.22;
    grp.add(bbL);

    // Overhead Cross-Flyover Bridge + Crisp Toll Gantry Sign + Giant Panoramic Billboard (every 4th seg)
    var bridgeGrp = new THREE.Group();
    var deck = new THREE.Mesh(new THREE.BoxGeometry(66, 1.55, 8.6), matConcrete);
    deck.position.set(0, 10.6, 0);
    bridgeGrp.add(deck);
    var para = new THREE.Mesh(new THREE.BoxGeometry(66, 1.1, 0.55), matConcrete);
    para.position.set(0, 11.8, 4.1);
    bridgeGrp.add(para);

    var signMesh = new THREE.Mesh(new THREE.PlaneGeometry(13.2, 3.3), matRoadSigns[segIdx % matRoadSigns.length]);
    signMesh.position.set(0, 10.1, 4.42);
    bridgeGrp.add(signMesh);

    var topAd = createBillboardMesh(12.4, 5.6, 0.0, (segIdx + 1) % 6);
    topAd.position.set(0, 15.2, 4.25);
    bridgeGrp.add(topAd);
    grp.add(bridgeGrp);

    // ---- MULTI-ROW ULTRA-HD METROPOLITAN SKYSCRAPERS ----
    var bldInfo = [];
    [-1, 1].forEach(function (side) {
      for (var row = 0; row < 2; row++) {
        var mesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), matBuildingStyles[0]);
        var roof = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), matConcrete);
        var trim = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), row === 0 ? matRoofTrimCyan : matRoofTrimGold);
        var beacon = new THREE.Mesh(new THREE.SphereGeometry(0.42, 8, 8), matBeacon);
        grp.add(mesh, roof, trim, beacon);
        roofTrims.push(trim);
        blinkingBeacons.push({ mesh: beacon, phase: segIdx + side * 2 + row });
        bldInfo.push({ side: side, row: row, mesh: mesh, roof: roof, trim: trim, beacon: beacon });
      }
    });

    grp.userData = {
      id: segIdx,
      bbR: bbR,
      bbL: bbL,
      bridgeGrp: bridgeGrp,
      signMesh: signMesh,
      topAd: topAd,
      bldInfo: bldInfo
    };

    configureSegmentVisuals(grp, segIdx);
    scene.add(grp);
    return grp;
  }

  function configureSegmentVisuals(grp, segId) {
    var ud = grp.userData;
    ud.id = segId;

    // Assign rotating HD billboard designs
    var adR = ((segId * 5 + 1) % 6 + 6) % 6;
    var adL = ((segId * 5 + 4) % 6 + 6) % 6;
    ud.bbR.userData.screen.material = matBillboards[adR];
    ud.bbL.userData.screen.material = matBillboards[adL];

    // Show overhead bridge + toll gantry sign every 4 segments
    var showBridge = (((segId % 4) + 4) % 4) === 0;
    ud.bridgeGrp.visible = showBridge;
    if (showBridge) {
      ud.signMesh.material = matRoadSigns[(((segId / 4) | 0) % 3 + 3) % 3];
      ud.topAd.userData.screen.material = matBillboards[((segId + 2) % 6 + 6) % 6];
    }

    // Deterministic varied skyscraper geometry & PBR styles
    ud.bldInfo.forEach(function (b, idx) {
      var seed = Math.abs(segId * 137 + b.side * 59 + b.row * 97 + idx * 17) + 11;
      function rnd(off) {
        var x = Math.sin(seed * 12.9898 + off * 78.233) * 43758.5453;
        return x - Math.floor(x);
      }
      var styleIdx = Math.floor(rnd(1) * matBuildingStyles.length) % matBuildingStyles.length;
      var bw = (b.row === 0 ? 14 : 18) + rnd(2) * 10;
      var bd = (b.row === 0 ? 15 : 18) + rnd(3) * 9;
      var bh = (b.row === 0 ? 32 : 52) + rnd(4) * (b.row === 0 ? 58 : 74);

      var bx = b.side < 0
        ? (-24 - b.row * 22 - bw * 0.5 - rnd(5) * 4)
        : ( 25 + b.row * 22 + bw * 0.5 + rnd(5) * 4);
      var bz = b.row === 0 ? 0 : -11;

      b.mesh.material = matBuildingStyles[styleIdx];
      b.mesh.scale.set(bw, bh, bd);
      b.mesh.position.set(bx, bh * 0.5, bz);

      b.roof.scale.set(bw * 0.68, 3.6, bd * 0.68);
      b.roof.position.set(bx, bh + 1.8, bz);

      b.trim.scale.set(bw + 0.25, 0.36, bd + 0.25);
      b.trim.position.set(bx, bh + 0.16, bz);

      b.beacon.position.set(bx, bh + 4.1, bz);
    });
  }

  for (var si = 0; si < NUM_SEGS; si++) {
    var seg = buildWorldSegment(si);
    seg.position.z = 26 - si * SEG_LEN;
    segments.push(seg);
  }

  // ===================== ULTRA-DETAILED 3D VEHICLES =====================
  function createDetailedVehicle(colorHex, type, isPlayer) {
    var root = new THREE.Group();
    var wheels = [];

    var paintMat = new THREE.MeshPhysicalMaterial({
      color: colorHex,
      roughness: isPlayer ? 0.16 : 0.22,
      metalness: isPlayer ? 0.72 : 0.58,
      clearcoat: 1.0,
      clearcoatRoughness: 0.08,
      envMapIntensity: 1.45
    });

    var tailMat = new THREE.MeshStandardMaterial({
      color: 0xff161a,
      emissive: new THREE.Color(0xff1212),
      emissiveIntensity: 1.2,
      roughness: 0.15
    });

    var headMat = new THREE.MeshStandardMaterial({
      color: 0xfffdf2,
      emissive: new THREE.Color(0xfff6dc),
      emissiveIntensity: 1.4,
      roughness: 0.1
    });

    // Soft Ground Contact Shadow
    var shadowC = document.createElement('canvas');
    shadowC.width = 64; shadowC.height = 64;
    var sctx = shadowC.getContext('2d');
    var sg = sctx.createRadialGradient(32, 32, 8, 32, 32, 30);
    sg.addColorStop(0, 'rgba(0,0,0,0.72)');
    sg.addColorStop(1, 'rgba(0,0,0,0)');
    sctx.fillStyle = sg; sctx.fillRect(0, 0, 64, 64);
    var contactShadow = new THREE.Mesh(
      new THREE.PlaneGeometry(type >= 2 ? 3.2 : 2.5, type >= 2 ? 8.2 : 5.2),
      new THREE.MeshBasicMaterial({ map: new THREE.CanvasTexture(shadowC), transparent: true, depthWrite: false })
    );
    contactShadow.rotation.x = -Math.PI / 2;
    contactShadow.position.y = 0.025;
    root.add(contactShadow);

    function addWheel(x, y, z, radius, width) {
      var wg = new THREE.Group();
      wg.position.set(x, y, z);
      var tire = new THREE.Mesh(new THREE.CylinderGeometry(radius, radius, width, 20), matTire);
      tire.rotation.z = Math.PI / 2;
      wg.add(tire);
      var rim = new THREE.Mesh(new THREE.CylinderGeometry(radius * 0.64, radius * 0.64, width + 0.02, 12), matRim);
      rim.rotation.z = Math.PI / 2;
      wg.add(rim);
      root.add(wg);
      wheels.push(wg);
    }

    if (type === 2) {
      // Box Cargo Truck
      var box = new THREE.Mesh(new THREE.BoxGeometry(2.42, 2.45, 5.4), new THREE.MeshStandardMaterial({ color: 0xedf0f5, roughness: 0.42, metalness: 0.18 }));
      box.position.set(0, 1.72, 0.45);
      box.castShadow = true;
      root.add(box);
      var stripe = new THREE.Mesh(new THREE.BoxGeometry(2.46, 0.36, 5.2), paintMat);
      stripe.position.set(0, 1.75, 0.45);
      root.add(stripe);
      var cab = new THREE.Mesh(new THREE.BoxGeometry(2.30, 1.95, 1.75), paintMat);
      cab.position.set(0, 1.32, -2.95);
      cab.castShadow = true;
      root.add(cab);
      var wind = new THREE.Mesh(new THREE.BoxGeometry(2.08, 0.90, 0.10), matGlassDark);
      wind.position.set(0, 1.65, -3.84);
      root.add(wind);

      [-0.88, 0.88].forEach(function (tx) {
        var tl = new THREE.Mesh(new THREE.BoxGeometry(0.48, 0.22, 0.08), tailMat);
        tl.position.set(tx, 0.72, 3.16);
        root.add(tl);
      });
      [-2.3, 1.85].forEach(function (wz) {
        addWheel(-1.16, 0.46, wz, 0.46, 0.34);
        addWheel( 1.16, 0.46, wz, 0.46, 0.34);
      });
    } else if (type === 3) {
      // Indonesian TransJakarta / City Bus
      var busBody = new THREE.Mesh(new THREE.BoxGeometry(2.50, 2.65, 8.0), paintMat);
      busBody.position.set(0, 1.75, 0);
      busBody.castShadow = true;
      root.add(busBody);
      var busWin = new THREE.Mesh(new THREE.BoxGeometry(2.54, 1.05, 7.6), matGlassDark);
      busWin.position.set(0, 2.08, -0.05);
      root.add(busWin);
      [-0.92, 0.92].forEach(function (tx) {
        var tl = new THREE.Mesh(new THREE.BoxGeometry(0.52, 0.26, 0.08), tailMat);
        tl.position.set(tx, 0.85, 4.02);
        root.add(tl);
      });
      [-2.5, 2.3].forEach(function (wz) {
        addWheel(-1.22, 0.48, wz, 0.48, 0.34);
        addWheel( 1.22, 0.48, wz, 0.48, 0.34);
      });
    } else {
      // Sports GT Car (Player) / Sedan / SUV
      var isSUV = (type === 1);
      var bodyH = isSUV ? 0.78 : 0.60;
      var cabH = isSUV ? 0.74 : 0.52;
      var cabL = isSUV ? 2.70 : 2.05;

      var lower = new THREE.Mesh(new THREE.BoxGeometry(1.96, bodyH, 4.46), paintMat);
      lower.position.set(0, 0.56, 0);
      lower.castShadow = true;
      root.add(lower);

      // Carbon side skirts & rear diffuser
      var skirt = new THREE.Mesh(new THREE.BoxGeometry(2.00, 0.16, 4.50), matDarkSteel);
      skirt.position.set(0, 0.25, 0.02);
      root.add(skirt);

      var cabin = new THREE.Mesh(new THREE.BoxGeometry(1.58, cabH, cabL), paintMat);
      cabin.position.set(0, 0.56 + bodyH * 0.5 + cabH * 0.45, 0.18);
      cabin.castShadow = true;
      root.add(cabin);

      var glass = new THREE.Mesh(new THREE.BoxGeometry(1.63, cabH * 0.74, cabL * 0.94), matGlassDark);
      glass.position.set(0, 0.56 + bodyH * 0.5 + cabH * 0.43, 0.18);
      root.add(glass);

      // Side mirrors
      [-1.04, 1.04].forEach(function (mx) {
        var mir = new THREE.Mesh(new THREE.BoxGeometry(0.22, 0.12, 0.18), paintMat);
        mir.position.set(mx, 0.90, -0.55);
        root.add(mir);
      });

      // Headlights
      [-0.68, 0.68].forEach(function (hx) {
        var hl = new THREE.Mesh(new THREE.BoxGeometry(0.46, 0.15, 0.06), headMat);
        hl.position.set(hx, 0.58, -2.24);
        root.add(hl);
      });

      // Taillights
      [-0.66, 0.66].forEach(function (tx) {
        var tl = new THREE.Mesh(new THREE.BoxGeometry(0.54, 0.15, 0.06), tailMat);
        tl.position.set(tx, 0.64, 2.24);
        root.add(tl);
      });

      // License Plate
      var plate = new THREE.Mesh(
        new THREE.BoxGeometry(0.52, 0.16, 0.05),
        new THREE.MeshStandardMaterial({ color: 0xf4f6f8, emissive: 0x22262e, roughness: 0.4 })
      );
      plate.position.set(0, 0.42, 2.25);
      root.add(plate);

      if (isPlayer) {
        // GT Carbon Rear Wing + Full-Width LED Tail Bar + Twin Racing Stripes + Nitro Exhaust Flames
        var wing = new THREE.Mesh(new THREE.BoxGeometry(1.90, 0.07, 0.36), matDarkSteel);
        wing.position.set(0, 1.08, 2.04);
        wing.castShadow = true;
        root.add(wing);
        [-0.52, 0.52].forEach(function (sx) {
          var strut = new THREE.Mesh(new THREE.BoxGeometry(0.07, 0.32, 0.22), matDarkSteel);
          strut.position.set(sx, 0.90, 2.02);
          root.add(strut);
        });

        var tailBar = new THREE.Mesh(new THREE.BoxGeometry(1.72, 0.055, 0.06), tailMat);
        tailBar.position.set(0, 0.64, 2.245);
        root.add(tailBar);

        var stripeMat = new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 0.2, metalness: 0.2 });
        [-0.14, 0.14].forEach(function (rx) {
          var st = new THREE.Mesh(new THREE.BoxGeometry(0.13, 0.015, 1.65), stripeMat);
          st.position.set(rx, 0.87, -1.30);
          root.add(st);
        });

        // Volumetric Headlight Cones on Road (visible at dusk/night/rain)
        var beamGeo = new THREE.PlaneGeometry(3.8, 34);
        var beamCanvas = document.createElement('canvas');
        beamCanvas.width = 128; beamCanvas.height = 256;
        var bctx = beamCanvas.getContext('2d');
        var bg = bctx.createLinearGradient(64, 256, 64, 0);
        bg.addColorStop(0, 'rgba(255,248,220,0.48)');
        bg.addColorStop(0.55, 'rgba(255,245,210,0.16)');
        bg.addColorStop(1, 'rgba(255,245,210,0)');
        bctx.fillStyle = bg;
        bctx.beginPath();
        bctx.moveTo(46, 256); bctx.lineTo(82, 256); bctx.lineTo(126, 0); bctx.lineTo(2, 0);
        bctx.closePath(); bctx.fill();
        var beamMat = new THREE.MeshBasicMaterial({
          map: new THREE.CanvasTexture(beamCanvas),
          transparent: true,
          blending: THREE.AdditiveBlending,
          depthWrite: false,
          opacity: 0
        });
        var beams = [];
        [-0.72, 0.72].forEach(function (bx) {
          var bm = new THREE.Mesh(beamGeo, beamMat);
          bm.rotation.x = -Math.PI / 2;
          bm.position.set(bx, 0.06, -19.2);
          root.add(bm);
          beams.push(bm);
        });
        root.userData.beamMat = beamMat;

        // Dual Nitro Flames
        var flameMat = new THREE.MeshBasicMaterial({
          color: 0x38d8ff,
          transparent: true,
          opacity: 0.92,
          blending: THREE.AdditiveBlending
        });
        var flames = [];
        [-0.44, 0.44].forEach(function (fx) {
          var fl = new THREE.Mesh(new THREE.ConeGeometry(0.14, 1.15, 10), flameMat);
          fl.rotation.x = Math.PI / 2;
          fl.position.set(fx, 0.32, 2.75);
          fl.visible = false;
          root.add(fl);
          flames.push(fl);
        });
        root.userData.flames = flames;
      }

      [-1.40, 1.40].forEach(function (wz) {
        addWheel(-0.96, 0.36, wz, 0.36, 0.28);
        addWheel( 0.96, 0.36, wz, 0.36, 0.28);
      });
    }

    root.userData.wheels = wheels;
    root.userData.tailMat = tailMat;
    root.userData.headMat = headMat;
    root.userData.paintMat = paintMat;
    return root;
  }

  // Player GT Car (Metallic Crimson Red)
  var playerCar = createDetailedVehicle(0xd9111c, 0, true);
  scene.add(playerCar);

  // Traffic Pool (Sedans, SUVs, Box Trucks, City Buses)
  var trafficColors = [0xe8edf2, 0x1e2430, 0x1d4fa8, 0xb81820, 0x7b8491, 0xe0a114, 0x12785d, 0x2088c8];
  var trafficPool = [];
  for (var ti = 0; ti < 14; ti++) {
    var r = Math.random();
    var vType = r < 0.48 ? 0 : (r < 0.74 ? 1 : (r < 0.90 ? 2 : 3));
    var mesh = createDetailedVehicle(trafficColors[ti % trafficColors.length], vType, false);
    scene.add(mesh);
    trafficPool.push({
      mesh: mesh,
      type: vType,
      lane: 0,
      x: 0,
      z: -60,
      speed: 20,
      passed: false,
      honkReact: 0,
      halfW: vType >= 2 ? 1.24 : 0.96,
      halfL: vType === 3 ? 4.05 : (vType === 2 ? 3.55 : 2.22)
    });
  }

  // Elevated Flyover Traffic Pool
  var flyTraffic = [];
  for (var fi = 0; fi < 10; fi++) {
    var fMesh = createDetailedVehicle(trafficColors[(fi + 3) % trafficColors.length], fi % 2, false);
    var dir = (fi % 2 === 0) ? 1 : -1;
    if (dir < 0) fMesh.rotation.y = Math.PI;
    scene.add(fMesh);
    flyTraffic.push({
      mesh: fMesh,
      laneOff: dir > 0 ? -2.2 : 2.2,
      z: -25 - fi * 35,
      speed: dir > 0 ? 22 : -20
    });
  }

  // ===================== 3D RAIN PARTICLE STREAKS (1 DRAW CALL) =====================
  var rainPositions = new Float32Array(NUM_RAINDROPS * 6);
  var rainData = [];
  for (var ri = 0; ri < NUM_RAINDROPS; ri++) {
    rainData.push({
      x: (Math.random() - 0.5) * 34,
      y: Math.random() * 18,
      z: 6 - Math.random() * 60,
      spd: 24 + Math.random() * 12
    });
  }
  var rainGeo = new THREE.BufferGeometry();
  rainGeo.setAttribute('position', new THREE.BufferAttribute(rainPositions, 3));
  var rainMat = new THREE.LineBasicMaterial({
    color: 0xd0eaff,
    transparent: true,
    opacity: 0.0,
    depthWrite: false
  });
  var rainLines = new THREE.LineSegments(rainGeo, rainMat);
  rainLines.frustumCulled = false;
  scene.add(rainLines);

  // ===================== GAME & ENVIRONMENT STATE =====================
  var audio = new window.VirAudio();
  var bestScore = parseInt(localStorage.getItem('vir_nyalip_best') || '0', 10) || 0;
  elBest.textContent = bestScore.toLocaleString('id-ID');

  var state = {
    paused: false,
    gameOver: false,
    camMode: 0, // 0=Chase, 1=Hood/Cockpit, 2=High Cinematic
    elapsed: 0,
    worldDist: 0,
    playerX: LANE_X[2],
    playerVX: 0,
    playerRoll: 0,
    speed: 26,
    nitro: 1,
    wheelSpin: 0,
    score: 0,
    combo: 0,
    overtakes: 0,
    comboTimer: 0,
    shake: 0,

    // 100% Automatic Day-Sunset-Night & Rain/Reda Weather Cycle
    timeOfDay: 0.14,
    nightFactor: 0,
    sunsetFactor: 0,
    weatherPhase: 0, // 0=CERAH, 1=MENDUNG, 2=GERIMIS, 3=HUJAN DERAS, 4=REDA
    weatherElapsed: 0,
    weatherDuration: 18,
    cloudFactor: 0,
    rainFactor: 0,
    wetness: 0,
    lightningFlash: 0,
    nextLightningIn: 6
  };

  var input = { left: false, right: false, gas: false, brake: false, horn: false };

  function resetGame() {
    state.gameOver = false;
    state.worldDist = 0;
    state.playerX = LANE_X[2];
    state.playerVX = 0;
    state.playerRoll = 0;
    state.speed = 26;
    state.nitro = 1;
    state.score = 0;
    state.combo = 0;
    state.overtakes = 0;
    state.comboTimer = 0;
    state.shake = 0;
    elGameOver.classList.add('hidden');
    elComboToast.classList.add('hidden');

    for (var i = 0; i < trafficPool.length; i++) {
      var c = trafficPool[i];
      c.lane = Math.floor(Math.random() * 4);
      c.x = LANE_X[c.lane];
      c.z = -50 - i * 26 - Math.random() * 10;
      c.speed = c.type >= 2 ? (14 + Math.random() * 4) : (18 + Math.random() * 11);
      c.passed = false;
      c.honkReact = 0;
      c.mesh.position.set(c.x, 0, c.z);
    }
  }

  // ===================== INPUT BINDINGS (TOUCH + KEYBOARD) =====================
  function bindTouchBtn(id, key) {
    var el = document.getElementById(id);
    if (!el) return;
    function down(ev) {
      ev.preventDefault();
      audio.init();
      input[key] = true;
      el.classList.add('pressed');
    }
    function up(ev) {
      ev.preventDefault();
      input[key] = false;
      el.classList.remove('pressed');
    }
    el.addEventListener('pointerdown', down);
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
    el.addEventListener('pointerleave', up);
  }
  bindTouchBtn('btn-left', 'left');
  bindTouchBtn('btn-right', 'right');
  bindTouchBtn('btn-gas', 'gas');
  bindTouchBtn('btn-brake', 'brake');
  bindTouchBtn('btn-horn', 'horn');

  document.getElementById('btn-cam').addEventListener('click', function () {
    audio.init();
    state.camMode = (state.camMode + 1) % 3;
  });

  var btnMute = document.getElementById('btn-mute');
  btnMute.addEventListener('click', function () {
    audio.init();
    audio.setMuted(!audio.muted);
    btnMute.classList.toggle('muted', audio.muted);
    btnMute.textContent = audio.muted ? 'MUTE' : 'SFX';
  });

  document.getElementById('btn-restart').addEventListener('click', function () {
    audio.init();
    resetGame();
  });

  window.addEventListener('keydown', function (e) {
    audio.init();
    if (e.code === 'ArrowLeft' || e.code === 'KeyA') input.left = true;
    if (e.code === 'ArrowRight' || e.code === 'KeyD') input.right = true;
    if (e.code === 'ArrowUp' || e.code === 'KeyW' || e.code === 'Space') input.gas = true;
    if (e.code === 'ArrowDown' || e.code === 'KeyS') input.brake = true;
    if (e.code === 'KeyH') input.horn = true;
    if (e.code === 'KeyC') state.camMode = (state.camMode + 1) % 3;
    if (e.code === 'Enter' && state.gameOver) resetGame();
  });
  window.addEventListener('keyup', function (e) {
    if (e.code === 'ArrowLeft' || e.code === 'KeyA') input.left = false;
    if (e.code === 'ArrowRight' || e.code === 'KeyD') input.right = false;
    if (e.code === 'ArrowUp' || e.code === 'KeyW' || e.code === 'Space') input.gas = false;
    if (e.code === 'ArrowDown' || e.code === 'KeyS') input.brake = false;
    if (e.code === 'KeyH') input.horn = false;
  });

  window.onVirPause = function () { state.paused = true; audio.setMuted(true); };
  window.onVirResume = function () { state.paused = false; audio.setMuted(btnMute.classList.contains('muted')); };

  window.addEventListener('resize', function () {
    renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    renderer.setSize(window.innerWidth, window.innerHeight, false);
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
  });

  // ===================== AUTOMATIC WEATHER & DAY-NIGHT ENGINE =====================
  function advanceWeather() {
    state.weatherElapsed = 0;
    state.weatherPhase = (state.weatherPhase + 1) % 5;
    if (state.weatherPhase === 0) state.weatherDuration = 16 + Math.random() * 10;      // CERAH
    else if (state.weatherPhase === 1) state.weatherDuration = 7 + Math.random() * 4;   // MENDUNG
    else if (state.weatherPhase === 2) state.weatherDuration = 8 + Math.random() * 4;   // GERIMIS
    else if (state.weatherPhase === 3) {
      state.weatherDuration = 16 + Math.random() * 9;                                   // HUJAN DERAS
      state.nextLightningIn = 3 + Math.random() * 4;
    } else state.weatherDuration = 9 + Math.random() * 4;                               // REDA
  }

  var tmpDay = new THREE.Color(), tmpSun = new THREE.Color(), tmpNgt = new THREE.Color();
  var tmpFog = new THREE.Color(), tmpStorm = new THREE.Color();

  function updateEnvironment(dt) {
    state.elapsed += dt;

    // 1. Automatic Day -> Sunset -> Night -> Dawn (~82 seconds full cycle)
    state.timeOfDay = (state.timeOfDay + dt / 82) % 1;
    var tNight = 0, tSunset = 0;
    if (state.timeOfDay < 0.36) {
      tNight = 0; tSunset = 0;
    } else if (state.timeOfDay < 0.50) {
      var p1 = (state.timeOfDay - 0.36) / 0.14;
      tSunset = Math.sin(p1 * Math.PI);
      tNight = Math.max(0, Math.min(1, (p1 - 0.35) / 0.65));
    } else if (state.timeOfDay < 0.86) {
      tNight = 1; tSunset = 0;
    } else {
      var p2 = (state.timeOfDay - 0.86) / 0.14;
      tSunset = Math.sin(p2 * Math.PI) * 0.75;
      tNight = 1 - p2;
    }
    state.nightFactor += (tNight - state.nightFactor) * Math.min(1, dt * 1.6);
    state.sunsetFactor += (tSunset - state.sunsetFactor) * Math.min(1, dt * 1.6);

    // 2. Automatic Weather State Machine
    state.weatherElapsed += dt;
    if (state.weatherElapsed >= state.weatherDuration) advanceWeather();

    var tCloud = 0, tRain = 0;
    if (state.weatherPhase === 0) { tCloud = 0; tRain = 0; }
    else if (state.weatherPhase === 1) { tCloud = 0.74; tRain = 0; }
    else if (state.weatherPhase === 2) { tCloud = 0.90; tRain = 0.38; }
    else if (state.weatherPhase === 3) { tCloud = 1.0; tRain = 1.0; }
    else {
      var prog = Math.min(1, state.weatherElapsed / Math.max(1, state.weatherDuration));
      tCloud = 0.78 * (1 - prog * 0.76);
      tRain = 0.42 * (1 - prog);
    }

    state.cloudFactor += (tCloud - state.cloudFactor) * Math.min(1, dt * 0.48);
    state.rainFactor += (tRain - state.rainFactor) * Math.min(1, dt * 0.55);
    if (state.rainFactor < 0.005 && tRain <= 0) state.rainFactor = 0;

    if (state.rainFactor > 0.08) {
      state.wetness += (Math.min(1, state.rainFactor * 1.25) - state.wetness) * Math.min(1, dt * 0.5);
    } else {
      state.wetness = Math.max(0, state.wetness - dt * 0.055);
    }

    // 3. Automatic Lightning & Thunder during Heavy Rain
    state.lightningFlash = Math.max(0, state.lightningFlash - dt * 4.2);
    if (state.rainFactor > 0.72) {
      state.nextLightningIn -= dt;
      if (state.nextLightningIn <= 0) {
        state.lightningFlash = 1.0;
        audio.playThunder();
        state.nextLightningIn = 6.5 + Math.random() * 9.0;
      }
    }
    elLightning.style.opacity = (state.lightningFlash * 0.42).toFixed(2);
    elRainLens.style.opacity = Math.min(1, state.rainFactor * 0.95).toFixed(2);

    // 4. Apply Sky, Lighting, Wet PBR Road, Glowing Buildings & Billboards
    skyUniforms.uNight.value = state.nightFactor;
    skyUniforms.uSunset.value = state.sunsetFactor;
    skyUniforms.uCloud.value = state.cloudFactor;
    skyUniforms.uLightning.value = state.lightningFlash;
    skyUniforms.uTime.value = state.elapsed;

    tmpDay.setRGB(1.0, 0.95, 0.86);
    tmpSun.setRGB(1.0, 0.56, 0.28);
    tmpNgt.setRGB(0.28, 0.40, 0.72);
    sunLight.color.copy(tmpDay).lerp(tmpSun, state.sunsetFactor).lerp(tmpNgt, state.nightFactor);
    sunLight.intensity = (1.75 - state.nightFactor * 1.25) * (1 - state.cloudFactor * 0.52) + state.lightningFlash * 2.2;
    sunLight.position.set(26, 42 - state.sunsetFactor * 24, state.playerX - 30);

    hemiLight.intensity = (0.85 - state.nightFactor * 0.52) * (1 - state.cloudFactor * 0.28) + state.lightningFlash * 0.8;

    tmpFog.setRGB(0.76, 0.83, 0.91);
    tmpSun.setRGB(0.84, 0.48, 0.34);
    tmpNgt.setRGB(0.05, 0.08, 0.16);
    tmpFog.lerp(tmpSun, state.sunsetFactor).lerp(tmpNgt, state.nightFactor);
    tmpStorm.setRGB(0.40, 0.45, 0.52).lerp(tmpNgt, state.nightFactor);
    tmpFog.lerp(tmpStorm, state.cloudFactor * 0.76);
    if (state.lightningFlash > 0.05) tmpFog.offsetHSL(0, 0, state.lightningFlash * 0.22);
    scene.fog.color.copy(tmpFog);
    scene.fog.density = 0.0033 + state.cloudFactor * 0.0018 + state.rainFactor * 0.0032 + state.nightFactor * 0.0009;

    // Wet mirror asphalt PBR transition!
    matAsphalt.roughness = 0.84 - state.wetness * 0.62;
    matAsphalt.clearcoat = 0.04 + state.wetness * 0.92;
    matAsphalt.clearcoatRoughness = 0.36 - state.wetness * 0.28;
    matAsphalt.emissiveIntensity = 0.18 + state.nightFactor * 1.65 + state.rainFactor * 0.65;

    // Streetlamps, Skyscraper Windows & LED Billboards glow automatically at dusk/night
    matLampGlow.emissiveIntensity = 0.25 + state.nightFactor * 3.4 + state.sunsetFactor * 1.4 + state.cloudFactor * 0.8;
    var winGlow = 0.12 + state.nightFactor * 1.65 + state.sunsetFactor * 0.60 + state.cloudFactor * 0.30;
    for (var bi = 0; bi < matBuildingStyles.length; bi++) {
      matBuildingStyles[bi].emissiveIntensity = winGlow;
    }
    var adGlow = 0.46 + state.nightFactor * 0.85 + state.sunsetFactor * 0.32 + state.cloudFactor * 0.24;
    for (var ai = 0; ai < matBillboards.length; ai++) {
      matBillboards[ai].emissiveIntensity = adGlow;
    }
    for (var ri2 = 0; ri2 < matRoadSigns.length; ri2++) {
      matRoadSigns[ri2].emissiveIntensity = 0.28 + state.nightFactor * 0.78 + state.cloudFactor * 0.25;
    }

    var showNightTrim = state.nightFactor > 0.25;
    for (var tr = 0; tr < roofTrims.length; tr++) roofTrims[tr].visible = showNightTrim;
    for (var bk = 0; bk < blinkingBeacons.length; bk++) {
      blinkingBeacons[bk].mesh.visible = showNightTrim && (Math.sin(state.elapsed * 3.8 + blinkingBeacons[bk].phase) > 0);
    }

    // Headlight beam & point light strength
    var hlStrength = Math.min(1, state.nightFactor * 1.15 + state.cloudFactor * 0.28 + state.rainFactor * 0.35 + state.sunsetFactor * 0.32);
    if (playerCar.userData.beamMat) playerCar.userData.beamMat.opacity = hlStrength * 0.88;
    headlightPool.intensity = hlStrength * 3.4;
    headlightPool.position.set(state.playerX, 1.4, -12);

    // Swaying roadside trees (sway stronger during rain)
    var windAmp = 0.04 + state.rainFactor * 0.08;
    for (var ti2 = 0; ti2 < swayingTrees.length; ti2++) {
      var st = swayingTrees[ti2];
      st.crown.rotation.z = Math.sin(state.elapsed * (2.2 + state.rainFactor * 2.0) + st.phase) * windAmp;
    }

    // Update 3D Rain streaks
    rainLines.visible = state.rainFactor > 0.015;
    if (rainLines.visible) {
      rainMat.opacity = Math.min(0.68, state.rainFactor * 0.65);
      var pos = rainGeo.attributes.position.array;
      var activeCount = Math.floor(NUM_RAINDROPS * state.rainFactor);
      var streakH = 0.95 + state.rainFactor * 0.45 + state.speed * 0.016;
      var slantZ = state.speed * 0.026;
      for (var rIdx = 0; rIdx < NUM_RAINDROPS; rIdx++) {
        var d = rainData[rIdx];
        var base = rIdx * 6;
        if (rIdx >= activeCount) {
          pos[base] = pos[base + 1] = pos[base + 2] = pos[base + 3] = pos[base + 4] = pos[base + 5] = 0;
          continue;
        }
        d.y -= d.spd * (0.75 + state.rainFactor * 0.45) * dt;
        d.z += state.speed * dt * 0.92;
        if (d.y < 0 || d.z > 8) {
          d.x = state.playerX + (Math.random() - 0.5) * 30;
          d.y = 12 + Math.random() * 8;
          d.z = 4 - Math.random() * 54;
        }
        pos[base]     = d.x;
        pos[base + 1] = d.y;
        pos[base + 2] = d.z;
        pos[base + 3] = d.x;
        pos[base + 4] = d.y + streakH;
        pos[base + 5] = d.z - slantZ;
      }
      rainGeo.attributes.position.needsUpdate = true;
    }

    // HUD Badges
    elTimeBadge.textContent = state.nightFactor > 0.55 ? 'MALAM' : (state.sunsetFactor > 0.35 ? 'SENJA' : 'SIANG');
    var wNames = ['CERAH', 'MENDUNG', 'GERIMIS', 'HUJAN DERAS', 'REDA'];
    elWeatherBadge.textContent = wNames[state.weatherPhase] || 'CERAH';
  }

  // ===================== GAMEPLAY SIMULATION =====================
  function updateGameplay(dt) {
    if (state.gameOver) {
      state.speed = Math.max(0, state.speed - 36 * dt);
      state.shake = Math.max(0, state.shake - dt);
      audio.update(state.speed, false, false, state.rainFactor, true);
      elSpeedlines.classList.remove('active');
      return;
    }

    var usingNitro = false;
    var targetMax = 54;
    if (input.gas && state.nitro > 0.04) {
      targetMax = 76; // ~274 km/h
      state.nitro = Math.max(0, state.nitro - 0.27 * dt);
      usingNitro = true;
    } else {
      state.nitro = Math.min(1, state.nitro + 0.08 * dt);
    }

    var brakePow = 40 - state.wetness * 6;
    if (input.brake) {
      state.speed = Math.max(14, state.speed - brakePow * dt);
    } else if (usingNitro) {
      state.speed += (targetMax - state.speed) * Math.min(1, 3.2 * dt);
    } else {
      var cruise = input.gas ? 58 : 42;
      state.speed += (cruise - state.speed) * Math.min(1, 1.45 * dt);
    }

    var steer = (input.right ? 1 : 0) - (input.left ? 1 : 0);
    var grip = 12.5 - state.wetness * 2.6;
    state.playerVX += (steer * 11.8 - state.playerVX) * Math.min(1, grip * dt);
    state.playerX = Math.max(-ROAD_HALF_W + 1.25, Math.min(ROAD_HALF_W - 1.25, state.playerX + state.playerVX * dt));
    state.playerRoll += (-state.playerVX * 0.012 - state.playerRoll) * Math.min(1, 10 * dt);

    state.worldDist += state.speed * dt;
    state.wheelSpin += (state.speed / 0.36) * dt;
    state.score += state.speed * dt * (usingNitro ? 2.2 : 1.0);
    state.shake = Math.max(0, state.shake - dt);

    if (state.comboTimer > 0) {
      state.comboTimer -= dt;
      if (state.comboTimer <= 0) elComboToast.classList.add('hidden');
    }

    // Scroll Asphalt Texture seamlessly
    tex.asphalt.map.offset.y = -(state.worldDist * 0.068) % 1;
    tex.asphalt.bumpMap.offset.y = tex.asphalt.map.offset.y;
    tex.asphalt.roughnessMap.offset.y = tex.asphalt.map.offset.y;
    tex.asphalt.emissiveMap.offset.y = tex.asphalt.map.offset.y;

    // Recycle Pooled World Segments smoothly
    var dzWorld = state.speed * dt;
    for (var s = 0; s < segments.length; s++) {
      var seg = segments[s];
      seg.position.z += dzWorld;
      if (seg.position.z > 34) {
        seg.position.z -= NUM_SEGS * SEG_LEN;
        configureSegmentVisuals(seg, seg.userData.id + NUM_SEGS);
      }
    }

    // Update Player Car Transform, Wheels, Brakes & Nitro Flames
    playerCar.position.set(state.playerX, 0, 0);
    playerCar.rotation.set(input.brake ? 0.025 : (usingNitro ? -0.018 : 0), -state.playerVX * 0.014, state.playerRoll);
    playerCar.userData.tailMat.emissiveIntensity = (input.brake ? 3.8 : 1.2) + state.nightFactor * 1.4;
    playerCar.userData.wheels.forEach(function (w) { w.rotation.x = -state.wheelSpin; });
    if (playerCar.userData.flames) {
      var fScale = 0.8 + 0.35 * Math.sin(state.elapsed * 42);
      playerCar.userData.flames.forEach(function (fl) {
        fl.visible = usingNitro;
        fl.scale.set(1, fScale, 1);
      });
    }
    elSpeedlines.classList.toggle('active', usingNitro && state.speed > 55);

    // Update Highway Traffic + Collision + Near-Miss Overtake
    for (var i = 0; i < trafficPool.length; i++) {
      var c = trafficPool[i];
      c.z += (state.speed - c.speed) * dt;
      c.honkReact = Math.max(0, c.honkReact - dt * 2.2);
      if (input.horn && c.z < -4 && c.z > -42 && Math.abs(c.x - state.playerX) < 1.9) {
        c.honkReact = 1.0;
      }

      c.mesh.position.set(c.x, 0, c.z);
      c.mesh.userData.tailMat.emissiveIntensity = (c.honkReact > 0.2 ? 3.4 : 1.0) + state.nightFactor * 1.3;
      c.mesh.userData.wheels.forEach(function (w) { w.rotation.x -= (c.speed / 0.38) * dt; });

      var dx = Math.abs(state.playerX - c.x);
      var dz = Math.abs(c.z);
      if (dx < (0.86 + c.halfW) && dz < (2.05 + c.halfL)) {
        state.gameOver = true;
        state.shake = 0.55;
        audio.playCrash();
        if (window.VirNative && window.VirNative.vibrate) window.VirNative.vibrate(180);

        var finalScore = Math.floor(state.score);
        if (finalScore > bestScore) {
          bestScore = finalScore;
          localStorage.setItem('vir_nyalip_best', String(bestScore));
          elBest.textContent = bestScore.toLocaleString('id-ID');
        }
        elGoScore.textContent = finalScore.toLocaleString('id-ID');
        elGoBest.textContent = bestScore.toLocaleString('id-ID');
        elGoOvertakes.textContent = String(state.overtakes);
        elGameOver.classList.remove('hidden');
        return;
      }

      if (!c.passed && c.z > 2.4) {
        c.passed = true;
        if (dx < (c.halfW + 2.45) && state.speed > 30) {
          state.combo++;
          state.overtakes++;
          var bonus = (window.VirNative && window.VirNative.calcComboBonus)
            ? window.VirNative.calcComboBonus(state.combo, state.speed * 3.6, state.rainFactor > 0.3)
            : Math.round(160 + state.combo * 55);
          state.score += bonus;
          state.nitro = Math.min(1, state.nitro + 0.24);
          state.comboTimer = 1.65;
          elComboValue.textContent = 'x' + state.combo + ' +' + bonus;
          elComboToast.classList.remove('hidden');
          audio.playWhoosh(state.combo);
          if (window.VirNative && window.VirNative.vibrate) window.VirNative.vibrate(32);
        } else {
          state.combo = 0;
        }
      }

      if (c.z > 28) {
        c.passed = false;
        c.honkReact = 0;
        var minZ = -280;
        for (var j = 0; j < trafficPool.length; j++) {
          if (trafficPool[j].z < minZ) minZ = trafficPool[j].z;
        }
        c.lane = Math.floor(Math.random() * 4);
        c.x = LANE_X[c.lane];
        c.z = Math.min(-260, minZ - 20 - Math.random() * 18);
        c.speed = c.type >= 2 ? (14 + Math.random() * 4) : (18 + Math.random() * 12);
      }
    }

    // Update Flyover Traffic
    for (var fi2 = 0; fi2 < flyTraffic.length; fi2++) {
      var fc = flyTraffic[fi2];
      fc.z += (state.speed - fc.speed) * dt;
      if (fc.z > 40) fc.z -= 360;
      if (fc.z < -330) fc.z += 360;
      fc.mesh.position.set(FLY_L_X + fc.laneOff, FLY_L_Y + 0.50, fc.z);
    }

    // Update Audio & HUD
    audio.update(state.speed, usingNitro, input.horn, state.rainFactor, false);

    var kmh = Math.round(state.speed * 3.6);
    var gear = Math.min(6, Math.max(1, Math.floor(kmh / 42) + 1));
    elSpeed.textContent = String(kmh);
    elGear.textContent = 'G' + gear;
    elNitro.style.width = (state.nitro * 100).toFixed(1) + '%';
    elScore.textContent = Math.floor(state.score).toLocaleString('id-ID');
  }

  // ===================== DYNAMIC CAMERA & MAIN LOOP =====================
  function updateCamera() {
    var speedNorm = Math.max(0, Math.min(1, (state.speed - 20) / 56));
    var sx = state.shake > 0 ? Math.sin(state.elapsed * 78) * 0.42 * state.shake : 0;
    var sy = state.shake > 0 ? Math.cos(state.elapsed * 64) * 0.32 * state.shake : 0;

    if (state.camMode === 0) {
      // Dynamic Chase 3D Cam
      camera.fov = 58 + speedNorm * 15;
      camera.position.set(state.playerX * 0.68 + sx, 3.15 + sy, 6.95 + speedNorm * 0.72);
      camera.lookAt(state.playerX * 0.85, 1.38, -28);
    } else if (state.camMode === 1) {
      // High-Speed Hood / Cockpit Cam
      camera.fov = 66 + speedNorm * 14;
      camera.position.set(state.playerX + sx * 0.3, 1.36 + sy * 0.3, -0.55);
      camera.lookAt(state.playerX + state.playerVX * 0.08, 1.12, -40);
    } else {
      // Wide Cinematic Helicopter Chase Cam
      camera.fov = 56 + speedNorm * 12;
      camera.position.set(state.playerX * 0.45 + sx, 6.4 + sy, 11.2 + speedNorm * 1.1);
      camera.lookAt(state.playerX * 0.75, 1.2, -32);
    }
    camera.updateProjectionMatrix();
    skyDome.position.copy(camera.position);
  }

  resetGame();

  // Hide Loading Screen smoothly once first frame is ready
  setTimeout(function () {
    var ls = document.getElementById('loading-screen');
    if (ls) ls.classList.add('fade-out');
  }, 350);

  var lastTs = performance.now();
  function animate(now) {
    requestAnimationFrame(animate);
    var dt = Math.min(0.05, Math.max(0.001, (now - lastTs) / 1000));
    lastTs = now;
    if (state.paused) return;

    updateEnvironment(dt);
    updateGameplay(dt);
    updateCamera();
    renderer.render(scene, camera);
  }
  requestAnimationFrame(animate);
})();
