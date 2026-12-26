(function (global) {
  'use strict';

  function hash32(x) {
    x = ((x >>> 16) ^ x) * 0x45d9f3b;
    x = ((x >>> 16) ^ x) * 0x45d9f3b;
    x = (x >>> 16) ^ x;
    return x >>> 0;
  }

  function hashFloat(x) {
    return (hash32(x) & 0xffff) / 65535;
  }

  function configureTexture(tex, anisotropy, repeatX, repeatY, isColor, clampEdge) {
    tex.wrapS = clampEdge ? THREE.ClampToEdgeWrapping : THREE.RepeatWrapping;
    tex.wrapT = clampEdge ? THREE.ClampToEdgeWrapping : THREE.RepeatWrapping;
    if (repeatX !== undefined && repeatY !== undefined) {
      tex.repeat.set(repeatX, repeatY);
    }
    tex.anisotropy = anisotropy;
    tex.generateMipmaps = true;
    tex.minFilter = THREE.LinearMipmapLinearFilter;
    tex.magFilter = THREE.LinearFilter;
    if (isColor) {
      if ('colorSpace' in tex && THREE.SRGBColorSpace) {
        tex.colorSpace = THREE.SRGBColorSpace;
      } else {
        tex.encoding = THREE.sRGBEncoding;
      }
    }
    tex.needsUpdate = true;
    return tex;
  }

  function createCanvas(w, h) {
    var c = document.createElement('canvas');
    c.width = w;
    c.height = h;
    return c;
  }

  function drawRoundedRect(ctx, x, y, w, h, r) {
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.lineTo(x + w - r, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h - r);
    ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h);
    ctx.lineTo(x + r, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - r);
    ctx.lineTo(x, y + r);
    ctx.quadraticCurveTo(x, y, x + r, y);
    ctx.closePath();
  }

  // 1. ULTRA-HD 1024x1024 4-LANE ASPHALT PBR SET (Diffuse + Bump + Roughness + Road-Stud Emissive)
  function createAsphaltPBR(aniso) {
    var W = 1024, H = 1024;
    var cDiff = createCanvas(W, H), ctxD = cDiff.getContext('2d');
    var cBump = createCanvas(W, H), ctxB = cBump.getContext('2d');
    var cRough = createCanvas(W, H), ctxR = cRough.getContext('2d');
    var cEmis = createCanvas(W, H), ctxE = cEmis.getContext('2d');

    var imgD = ctxD.createImageData(W, H);
    var imgB = ctxB.createImageData(W, H);
    var imgR = ctxR.createImageData(W, H);
    var dD = imgD.data, dB = imgB.data, dR = imgR.data;

    for (var y = 0; y < H; y++) {
      var y4 = y >> 2, y16 = y >> 4;
      for (var x = 0; x < W; x++) {
        var u = x / W;
        var x4 = x >> 2, x16 = x >> 4;

        var hF = hash32((x * 733 + y * 1997) | 0);
        var hM = hash32((x4 * 313 + y4 * 617) | 0);
        var hC = hash32((x16 * 151 + y16 * 409) | 0);

        var fine = ((hF & 255) / 255 - 0.5) * 34;
        var med  = ((hM & 255) / 255 - 0.5) * 16;
        var coar = ((hC & 255) / 255 - 0.5) * 12;
        var glint = (hF & 1023) > 998 ? 28 : 0;

        // Subtle tire wear polish tracks per lane
        var lanePos = (u * 4) % 1;
        var t1 = (lanePos - 0.28) * 9.0;
        var t2 = (lanePos - 0.72) * 9.0;
        var wear = Math.exp(-t1 * t1) + Math.exp(-t2 * t2);

        var base = 42 + fine + med + coar + glint - wear * 10;
        var idx = (y * W + x) << 2;

        dD[idx]     = Math.max(14, Math.min(255, base));
        dD[idx + 1] = Math.max(15, Math.min(255, base + 1));
        dD[idx + 2] = Math.max(18, Math.min(255, base + 4));
        dD[idx + 3] = 255;

        var bumpVal = Math.max(0, Math.min(255, 128 + fine * 2.5 + med * 1.4));
        dB[idx] = dB[idx + 1] = dB[idx + 2] = bumpVal;
        dB[idx + 3] = 255;

        // Tire tracks & puddle patches are smoother (lower roughness value)
        var puddle = Math.sin(u * Math.PI * 6 + y * 0.012) * Math.cos(y * 0.018) * 28;
        var roughVal = Math.max(55, Math.min(245, 202 - wear * 46 - puddle + fine * 0.6));
        dR[idx] = dR[idx + 1] = dR[idx + 2] = roughVal;
        dR[idx + 3] = 255;
      }
    }
    ctxD.putImageData(imgD, 0, 0);
    ctxB.putImageData(imgB, 0, 0);
    ctxR.putImageData(imgR, 0, 0);

    // Crisp anti-aliased thermoplastic highway markings
    // Solid yellow outer shoulder lines
    ctxD.fillStyle = '#f0be28';
    ctxD.fillRect(0, 0, 28, H);
    ctxD.fillRect(W - 28, 0, 28, H);
    ctxD.fillStyle = 'rgba(255,255,255,0.16)';
    ctxD.fillRect(26, 0, 3, H);
    ctxD.fillRect(W - 29, 0, 3, H);

    // Crisp center double-dashed white line
    ctxD.fillStyle = '#f2f4f7';
    ctxD.fillRect(W * 0.5 - 12, 80, 8, 560);
    ctxD.fillRect(W * 0.5 + 4, 80, 8, 560);

    // Crisp outer lane dashes (25% and 75%)
    ctxD.fillStyle = '#ebeff4';
    ctxD.fillRect(W * 0.25 - 6, 120, 12, 400);
    ctxD.fillRect(W * 0.75 - 6, 120, 12, 400);

    // Subtle paint wear scratches on lines
    ctxD.fillStyle = 'rgba(35,38,44,0.22)';
    for (var s = 0; s < 80; s++) {
      var sx = hashFloat(s * 91 + 5) * W;
      var sy = hashFloat(s * 53 + 11) * H;
      ctxD.fillRect(sx, sy, 2, 18);
    }

    // Glowing highway reflector studs ("Mata Kucing") on Emissive Map
    ctxE.fillStyle = '#000000';
    ctxE.fillRect(0, 0, W, H);
    var studXs = [W * 0.25, W * 0.5, W * 0.75];
    for (var i = 0; i < studXs.length; i++) {
      var gx = studXs[i];
      var col = (i === 1) ? '#ffd24a' : '#e6f7ff';
      ctxD.fillStyle = col;
      ctxD.fillRect(gx - 6, 740, 12, 18);
      ctxE.fillStyle = col;
      ctxE.fillRect(gx - 6, 740, 12, 18);
    }

    return {
      map: configureTexture(new THREE.CanvasTexture(cDiff), aniso, 1, 28, true, false),
      bumpMap: configureTexture(new THREE.CanvasTexture(cBump), aniso, 1, 28, false, false),
      roughnessMap: configureTexture(new THREE.CanvasTexture(cRough), aniso, 1, 28, false, false),
      emissiveMap: configureTexture(new THREE.CanvasTexture(cEmis), aniso, 1, 28, true, false)
    };
  }

  // 2. ULTRA-HD 1024x1024 ARCHITECTURAL PRECAST CONCRETE PBR SET
  function createConcretePBR(aniso) {
    var W = 1024, H = 1024;
    var cDiff = createCanvas(W, H), ctxD = cDiff.getContext('2d');
    var cBump = createCanvas(W, H), ctxB = cBump.getContext('2d');
    var imgD = ctxD.createImageData(W, H);
    var imgB = ctxB.createImageData(W, H);
    var dD = imgD.data, dB = imgB.data;

    for (var y = 0; y < H; y++) {
      var py = y % 256;
      var hSeam = (py < 4 || py > 253);
      var hBevel = (py >= 4 && py < 8);
      for (var x = 0; x < W; x++) {
        var px = x % 256;
        var vSeam = (px < 3 || px > 253);
        var fine = ((hash32((x * 419 + y * 911) | 0) & 255) / 255 - 0.5) * 20;
        var blot = ((hash32(((x >> 4) * 193 + (y >> 4) * 353) | 0) & 255) / 255 - 0.5) * 18;
        var streak = ((hash32(x >> 2) & 255) / 255 - 0.5) * 9;

        var c = 166 + fine + blot + streak;
        if (hSeam || vSeam) c -= 38;
        else if (hBevel) c += 15;

        var bx = Math.min(Math.abs(px - 36), Math.abs(px - 220));
        var by = Math.min(Math.abs(py - 40), Math.abs(py - 216));
        if (bx * bx + by * by < 24) c -= 44;

        var idx = (y * W + x) << 2;
        dD[idx]     = Math.max(0, Math.min(255, c));
        dD[idx + 1] = Math.max(0, Math.min(255, c - 1));
        dD[idx + 2] = Math.max(0, Math.min(255, c - 4));
        dD[idx + 3] = 255;

        var bv = Math.max(0, Math.min(255, 130 + fine * 2.2 - (hSeam || vSeam ? 70 : 0)));
        dB[idx] = dB[idx + 1] = dB[idx + 2] = bv;
        dB[idx + 3] = 255;
      }
    }
    ctxD.putImageData(imgD, 0, 0);
    ctxB.putImageData(imgB, 0, 0);

    return {
      map: configureTexture(new THREE.CanvasTexture(cDiff), aniso, 1, 1, true, false),
      bumpMap: configureTexture(new THREE.CanvasTexture(cBump), aniso, 1, 1, false, false)
    };
  }

  // 3. FOUR DISTINCT ULTRA-HD 1024x1024 SKYSCRAPER FACADE PBR SETS (Diffuse + Emissive + Roughness)
  function createBuildingStyle(aniso, styleIdx) {
    var W = 1024, H = 1024;
    var cDiff = createCanvas(W, H), ctxD = cDiff.getContext('2d');
    var cEmis = createCanvas(W, H), ctxE = cEmis.getContext('2d');
    var cRough = createCanvas(W, H), ctxR = cRough.getContext('2d');

    ctxE.fillStyle = '#000000';
    ctxE.fillRect(0, 0, W, H);
    ctxR.fillStyle = '#c8c8c8'; // Frame rough
    ctxR.fillRect(0, 0, W, H);

    if (styleIdx === 0) {
      // Style 0: Modern Sapphire Curtain-Wall Office Tower
      ctxD.fillStyle = '#8b96a8';
      ctxD.fillRect(0, 0, W, H);
      var cols = 8, rows = 16, cw = W / cols, ch = H / rows;
      for (var r = 0; r < rows; r++) {
        for (var c = 0; c < cols; c++) {
          var x = c * cw + 6, y = r * ch + 8, ww = cw - 12, wh = ch - 14;
          var rnd = hashFloat(c * 79 + r * 211 + 19);
          // Glass pane is very glossy (low roughness)
          ctxR.fillStyle = '#1c1c1c';
          ctxR.fillRect(x, y, ww, wh);

          var g = ctxD.createLinearGradient(x, y, x + ww * 0.4, y + wh);
          if (rnd > 0.58) {
            var warm = rnd > 0.78;
            g.addColorStop(0, warm ? '#fff1cb' : '#daf2ff');
            g.addColorStop(0.55, warm ? '#f2c87d' : '#9ed4f5');
            g.addColorStop(1, warm ? '#9e7544' : '#537ea3');
            ctxD.fillStyle = g;
            ctxD.fillRect(x, y, ww, wh);

            // Interior ceiling strip light + Venetian blinds
            ctxD.fillStyle = 'rgba(255,255,255,0.45)';
            ctxD.fillRect(x + 8, y + 3, ww - 16, 5);
            ctxD.fillStyle = 'rgba(22,30,44,0.28)';
            if (rnd > 0.68) ctxD.fillRect(x + 12, y + wh - 15, ww * 0.42, 14);

            // Emissive night glow
            var eg = ctxE.createLinearGradient(x, y, x, y + wh);
            eg.addColorStop(0, warm ? '#ffe8a8' : '#bce8ff');
            eg.addColorStop(1, warm ? '#b87f35' : '#4a85b8');
            ctxE.fillStyle = eg;
            ctxE.fillRect(x, y, ww, wh);
          } else {
            g.addColorStop(0, rnd > 0.30 ? '#4d82b5' : '#1f3652');
            g.addColorStop(0.5, rnd > 0.30 ? '#2b547d' : '#132236');
            g.addColorStop(1, '#0f1c2e');
            ctxD.fillStyle = g;
            ctxD.fillRect(x, y, ww, wh);
          }

          // Subtle diagonal sky glass specular streak
          ctxD.fillStyle = 'rgba(185,225,255,0.12)';
          ctxD.beginPath();
          ctxD.moveTo(x, y);
          ctxD.lineTo(x + ww * 0.65, y);
          ctxD.lineTo(x, y + wh * 0.75);
          ctxD.closePath();
          ctxD.fill();

          // Slim aluminum center divider & blinds
          ctxD.fillStyle = 'rgba(28,36,48,0.62)';
          ctxD.fillRect(x + ww * 0.5 - 1.5, y, 3, wh);
          ctxE.fillStyle = '#000000';
          ctxE.fillRect(x + ww * 0.5 - 1.5, y, 3, wh);
        }
        // Horizontal architectural floor spandrel bevel
        ctxD.fillStyle = 'rgba(255,255,255,0.22)';
        ctxD.fillRect(0, r * ch, W, 2);
        ctxD.fillStyle = 'rgba(15,20,30,0.38)';
        ctxD.fillRect(0, r * ch + ch - 3, W, 3);
      }
    } else if (styleIdx === 1) {
      // Style 1: Luxury Concrete & Glass Balcony High-Rise Residential Tower
      ctxD.fillStyle = '#cbc6bc';
      ctxD.fillRect(0, 0, W, H);
      var cols1 = 6, rows1 = 14, cw1 = W / cols1, ch1 = H / rows1;
      for (var r1 = 0; r1 < rows1; r1++) {
        // Horizontal balcony slab + underside shadow
        ctxD.fillStyle = '#dedad0';
        ctxD.fillRect(0, r1 * ch1, W, 12);
        ctxD.fillStyle = 'rgba(25,28,36,0.38)';
        ctxD.fillRect(0, r1 * ch1 + 12, W, 5);
        for (var c1 = 0; c1 < cols1; c1++) {
          var x1 = c1 * cw1 + 16, y1 = r1 * ch1 + 17, w1 = cw1 - 32, h1 = ch1 - 21;
          var rnd1 = hashFloat(c1 * 113 + r1 * 307 + 71);
          ctxR.fillStyle = '#242424';
          ctxR.fillRect(x1, y1, w1, h1);

          if (rnd1 > 0.54) {
            var g1 = ctxD.createLinearGradient(x1, y1, x1, y1 + h1);
            g1.addColorStop(0, '#ffdfb0');
            g1.addColorStop(1, '#a66d38');
            ctxD.fillStyle = g1;
            ctxD.fillRect(x1, y1, w1, h1);
            ctxE.fillStyle = rnd1 > 0.75 ? '#ffcf82' : '#c98e47';
            ctxE.fillRect(x1, y1, w1, h1);
          } else {
            ctxD.fillStyle = '#243547';
            ctxD.fillRect(x1, y1, w1, h1);
          }
          // Glass balcony railing at lower third
          ctxD.fillStyle = 'rgba(130, 175, 205, 0.35)';
          ctxD.fillRect(x1, y1 + h1 * 0.58, w1, h1 * 0.42);
          ctxD.fillStyle = '#404854';
          ctxD.fillRect(x1, y1 + h1 * 0.56, w1, 4);
          ctxE.fillStyle = 'rgba(0,0,0,0.45)';
          ctxE.fillRect(x1, y1 + h1 * 0.56, w1, h1 * 0.44);
        }
      }
    } else if (styleIdx === 2) {
      // Style 2: Sleek Emerald/Cyan Corporate Skyscraper with Neon Vertical Fins
      ctxD.fillStyle = '#2d3b4d';
      ctxD.fillRect(0, 0, W, H);
      var cols2 = 10, rows2 = 18, cw2 = W / cols2, ch2 = H / rows2;
      for (var r2 = 0; r2 < rows2; r2++) {
        for (var c2 = 0; c2 < cols2; c2++) {
          var x2 = c2 * cw2 + 5, y2 = r2 * ch2 + 6, w2 = cw2 - 10, h2 = ch2 - 10;
          var rnd2 = hashFloat(c2 * 157 + r2 * 389 + 11);
          ctxR.fillStyle = '#141414';
          ctxR.fillRect(x2, y2, w2, h2);
          if (rnd2 > 0.62) {
            ctxD.fillStyle = '#d4f2ff';
            ctxD.fillRect(x2, y2, w2, h2);
            ctxE.fillStyle = '#8de0ff';
            ctxE.fillRect(x2, y2, w2, h2);
          } else {
            var g2 = ctxD.createLinearGradient(x2, y2, x2, y2 + h2);
            g2.addColorStop(0, '#2a6c7a');
            g2.addColorStop(1, '#102d3a');
            ctxD.fillStyle = g2;
            ctxD.fillRect(x2, y2, w2, h2);
          }
        }
      }
      // Signature vertical glowing cyan architectural LED fins on tower corners
      ctxD.fillStyle = '#7cf0ff';
      ctxD.fillRect(0, 0, 12, H);
      ctxD.fillRect(W - 12, 0, 12, H);
      ctxE.fillStyle = '#38e8ff';
      ctxE.fillRect(0, 0, 12, H);
      ctxE.fillRect(W - 12, 0, 12, H);
    } else {
      // Style 3: Golden-Bronze Executive Tower
      ctxD.fillStyle = '#5c4d3e';
      ctxD.fillRect(0, 0, W, H);
      var cols3 = 8, rows3 = 16, cw3 = W / cols3, ch3 = H / rows3;
      for (var r3 = 0; r3 < rows3; r3++) {
        for (var c3 = 0; c3 < cols3; c3++) {
          var x3 = c3 * cw3 + 6, y3 = r3 * ch3 + 7, w3 = cw3 - 12, h3 = ch3 - 12;
          var rnd3 = hashFloat(c3 * 191 + r3 * 433 + 5);
          ctxR.fillStyle = '#181818';
          ctxR.fillRect(x3, y3, w3, h3);
          if (rnd3 > 0.55) {
            ctxD.fillStyle = '#ffebb8';
            ctxD.fillRect(x3, y3, w3, h3);
            ctxE.fillStyle = '#ffcb6b';
            ctxE.fillRect(x3, y3, w3, h3);
          } else {
            var g3 = ctxD.createLinearGradient(x3, y3, x3 + w3, y3 + h3);
            g3.addColorStop(0, '#806444');
            g3.addColorStop(1, '#2b2016');
            ctxD.fillStyle = g3;
            ctxD.fillRect(x3, y3, w3, h3);
          }
        }
      }
    }

    return {
      map: configureTexture(new THREE.CanvasTexture(cDiff), aniso, 1, 1, true, false),
      emissiveMap: configureTexture(new THREE.CanvasTexture(cEmis), aniso, 1, 1, true, false),
      roughnessMap: configureTexture(new THREE.CanvasTexture(cRough), aniso, 1, 1, false, false)
    };
  }

  // 4. SIX ULTRA-HD 1024x512 LED BILLBOARD ARTWORKS (Cinema-sharp HTML5 Canvas2D!)
  function createBillboards(aniso) {
    var list = [];

    function finish(canvas) {
      return configureTexture(new THREE.CanvasTexture(canvas), aniso, 1, 1, true, true);
    }

    // Billboard 0: VIR TURBO GT 2026
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#07112b');
      bg.addColorStop(0.55, '#190a2a');
      bg.addColorStop(1, '#8c0f28');
      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, 1024, 512);

      // Speed light beams
      ctx.save();
      ctx.globalAlpha = 0.35;
      ctx.fillStyle = '#00e5ff';
      ctx.beginPath();
      ctx.moveTo(0, 440); ctx.lineTo(620, 0); ctx.lineTo(710, 0); ctx.lineTo(90, 440);
      ctx.fill();
      ctx.fillStyle = '#ff2a55';
      ctx.beginPath();
      ctx.moveTo(180, 512); ctx.lineTo(860, 0); ctx.lineTo(920, 0); ctx.lineTo(240, 512);
      ctx.fill();
      ctx.restore();

      // Studio radial halo behind hypercar
      var glow = ctx.createRadialGradient(740, 290, 20, 740, 290, 260);
      glow.addColorStop(0, 'rgba(0,225,255,0.45)');
      glow.addColorStop(1, 'rgba(0,225,255,0)');
      ctx.fillStyle = glow;
      ctx.fillRect(420, 20, 600, 480);

      // Detailed Hypercar Vector Silhouette
      ctx.fillStyle = '#0d111a';
      ctx.fillRect(500, 382, 470, 14);
      var carGrad = ctx.createLinearGradient(520, 210, 960, 355);
      carGrad.addColorStop(0, '#ff2640');
      carGrad.addColorStop(0.5, '#d60e26');
      carGrad.addColorStop(1, '#700614');
      ctx.fillStyle = carGrad;
      ctx.beginPath();
      ctx.moveTo(525, 345);
      ctx.quadraticCurveTo(540, 286, 625, 276);
      ctx.lineTo(700, 224);
      ctx.lineTo(845, 224);
      ctx.lineTo(925, 278);
      ctx.lineTo(962, 298);
      ctx.lineTo(955, 350);
      ctx.closePath();
      ctx.fill();

      // Glass cabin
      ctx.fillStyle = '#111e33';
      ctx.beginPath();
      ctx.moveTo(645, 274); ctx.lineTo(708, 232); ctx.lineTo(834, 232); ctx.lineTo(886, 274);
      ctx.closePath();
      ctx.fill();
      ctx.strokeStyle = '#6ceeff';
      ctx.lineWidth = 4;
      ctx.stroke();

      // Glowing headlight & taillight
      var hl = ctx.createRadialGradient(545, 310, 3, 545, 310, 48);
      hl.addColorStop(0, '#ffffff'); hl.addColorStop(0.35, '#7cf3ff'); hl.addColorStop(1, 'rgba(0,225,255,0)');
      ctx.fillStyle = hl;
      ctx.beginPath(); ctx.arc(545, 310, 48, 0, Math.PI * 2); ctx.fill();

      // Wheels
      [625, 862].forEach(function (wx) {
        ctx.fillStyle = '#12141a';
        ctx.beginPath(); ctx.arc(wx, 350, 44, 0, Math.PI * 2); ctx.fill();
        ctx.strokeStyle = '#dce7f5'; ctx.lineWidth = 7;
        ctx.beginPath(); ctx.arc(wx, 350, 27, 0, Math.PI * 2); ctx.stroke();
        ctx.fillStyle = '#ff3248';
        ctx.beginPath(); ctx.arc(wx + 8, 350, 10, 0, Math.PI * 2); ctx.fill();
      });

      // Crisp Typography
      drawRoundedRect(ctx, 56, 48, 210, 48, 12);
      ctx.fillStyle = '#00e1ff'; ctx.fill();
      ctx.fillStyle = '#061224'; ctx.font = '900 26px sans-serif';
      ctx.fillText('GT SERIES 2026', 68, 82);

      ctx.shadowColor = 'rgba(0,0,0,0.65)'; ctx.shadowBlur = 14; ctx.shadowOffsetY = 6;
      ctx.fillStyle = '#ffffff'; ctx.font = '900 94px sans-serif';
      ctx.fillText('VIR TURBO', 52, 206);
      ctx.fillStyle = '#ffd54a'; ctx.font = '800 44px sans-serif';
      ctx.fillText('RAJA JALAN RAYA 3D', 56, 268);
      ctx.shadowBlur = 0;

      ctx.fillStyle = '#00e5ff'; ctx.fillRect(56, 294, 410, 6);
      ctx.fillStyle = '#d6e6ff'; ctx.font = '700 28px sans-serif';
      ctx.fillText('TWIN-TURBO  •  NITRO MAX', 56, 344);
      ctx.fillStyle = '#00e5ff'; ctx.fillRect(0, 0, 1024, 10);
      ctx.fillStyle = '#ff2a55'; ctx.fillRect(0, 502, 1024, 10);
      list.push(finish(c));
    })();

    // Billboard 1: KOPI KOTA NUSANTARA (Luxury Espresso)
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#1f0e06');
      bg.addColorStop(0.55, '#4c2610');
      bg.addColorStop(1, '#7d441b');
      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, 1024, 512);

      // Warm golden bokeh
      var glow = ctx.createRadialGradient(780, 260, 25, 780, 260, 260);
      glow.addColorStop(0, 'rgba(255,198,92,0.38)');
      glow.addColorStop(1, 'rgba(255,198,92,0)');
      ctx.fillStyle = glow; ctx.fillRect(480, 0, 544, 512);

      // Coffee Cup & Saucer
      ctx.fillStyle = '#f2e5d5';
      drawRoundedRect(ctx, 635, 386, 285, 24, 12); ctx.fill();
      var cupG = ctx.createLinearGradient(685, 210, 870, 385);
      cupG.addColorStop(0, '#fffaf2'); cupG.addColorStop(1, '#d9c4aa');
      ctx.fillStyle = cupG;
      drawRoundedRect(ctx, 685, 218, 185, 170, 32); ctx.fill();
      ctx.strokeStyle = '#f2e5d5'; ctx.lineWidth = 18;
      ctx.beginPath(); ctx.arc(876, 298, 38, -Math.PI * 0.5, Math.PI * 0.5); ctx.stroke();
      ctx.fillStyle = '#3b1c0b';
      drawRoundedRect(ctx, 700, 228, 155, 24, 10); ctx.fill();
      ctx.fillStyle = '#d49434';
      drawRoundedRect(ctx, 704, 274, 146, 72, 12); ctx.fill();
      ctx.fillStyle = '#291206'; ctx.font = '900 32px sans-serif';
      ctx.fillText('ARABIKA', 710, 322);

      // Aromatic steam waves
      ctx.strokeStyle = 'rgba(255,240,210,0.62)';
      ctx.lineWidth = 8; ctx.lineCap = 'round';
      [740, 784, 828].forEach(function (sx, idx) {
        ctx.beginPath();
        ctx.moveTo(sx, 204);
        ctx.bezierCurveTo(sx - 24, 165, sx + 26, 130, sx - 6, 86 + idx * 10);
        ctx.stroke();
      });

      // Gold frame & crisp copy
      ctx.strokeStyle = '#e8b654'; ctx.lineWidth = 6;
      ctx.strokeRect(24, 24, 976, 464);
      ctx.shadowColor = 'rgba(0,0,0,0.6)'; ctx.shadowBlur = 12;
      ctx.fillStyle = '#fff1d0'; ctx.font = '900 88px sans-serif';
      ctx.fillText('KOPI KOTA', 58, 156);
      ctx.shadowBlur = 0;
      drawRoundedRect(ctx, 60, 188, 455, 68, 14);
      ctx.fillStyle = '#e5a438'; ctx.fill();
      ctx.fillStyle = '#241005'; ctx.font = '900 38px sans-serif';
      ctx.fillText('100% BIJI NUSANTARA', 82, 235);
      ctx.fillStyle = '#ffd996'; ctx.font = '700 34px sans-serif';
      ctx.fillText('SEGAR & NIKMAT 24 JAM', 60, 326);
      ctx.fillStyle = '#e0be8c'; ctx.font = '600 24px sans-serif';
      ctx.fillText('TERSEDIA DI REST AREA & PUSAT KOTA', 60, 384);
      list.push(finish(c));
    })();

    // Billboard 2: NEXUS 5G PRO MAX (Flagship Tech)
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#0d092b');
      bg.addColorStop(0.5, '#112c63');
      bg.addColorStop(1, '#0584b5');
      ctx.fillStyle = bg; ctx.fillRect(0, 0, 1024, 512);

      // 5G rings
      ctx.strokeStyle = 'rgba(85,240,255,0.35)'; ctx.lineWidth = 5;
      ctx.beginPath(); ctx.arc(785, 256, 175, 0, Math.PI * 2); ctx.stroke();
      ctx.strokeStyle = 'rgba(185,105,255,0.30)'; ctx.lineWidth = 4;
      ctx.beginPath(); ctx.arc(785, 256, 225, 0, Math.PI * 2); ctx.stroke();

      // Titanium Phone Mockup
      drawRoundedRect(ctx, 685, 48, 200, 416, 30);
      ctx.fillStyle = '#cbd8eb'; ctx.fill();
      drawRoundedRect(ctx, 695, 58, 180, 396, 24);
      ctx.fillStyle = '#090e1c'; ctx.fill();
      var scr = ctx.createLinearGradient(704, 68, 866, 444);
      scr.addColorStop(0, '#4f1fff'); scr.addColorStop(0.5, '#ff35a8'); scr.addColorStop(1, '#00e5ff');
      drawRoundedRect(ctx, 704, 68, 162, 376, 18);
      ctx.fillStyle = scr; ctx.fill();
      drawRoundedRect(ctx, 754, 78, 62, 14, 7);
      ctx.fillStyle = '#0a0f1c'; ctx.fill();
      ctx.fillStyle = '#ffffff'; ctx.font = '900 58px sans-serif';
      ctx.fillText('5G', 744, 275);

      // Copy
      drawRoundedRect(ctx, 58, 52, 245, 52, 26);
      ctx.fillStyle = '#a242ff'; ctx.fill();
      ctx.fillStyle = '#ffffff'; ctx.font = '800 28px sans-serif';
      ctx.fillText('TITANIUM PRO', 80, 88);

      ctx.shadowColor = 'rgba(0,0,0,0.55)'; ctx.shadowBlur = 14;
      ctx.fillStyle = '#ffffff'; ctx.font = '900 92px sans-serif';
      ctx.fillText('NEXUS 5G', 54, 212);
      ctx.shadowBlur = 0;
      ctx.fillStyle = '#6cf6ff'; ctx.font = '800 44px sans-serif';
      ctx.fillText('KAMERA 200MP ULTRA HD', 58, 282);
      ctx.fillStyle = '#a242ff'; ctx.fillRect(58, 314, 540, 6);
      ctx.fillStyle = '#e0eeff'; ctx.font = '700 28px sans-serif';
      ctx.fillText('LAYAR 144Hz  •  CHARGING 120W', 58, 370);
      list.push(finish(c));
    })();

    // Billboard 3: VIR AUTO ELECTRIC EV
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#042a38');
      bg.addColorStop(0.55, '#0b5c63');
      bg.addColorStop(1, '#10a388');
      ctx.fillStyle = bg; ctx.fillRect(0, 0, 1024, 512);

      // Glowing EV Emblem
      ctx.strokeStyle = '#ffffff'; ctx.lineWidth = 14;
      ctx.beginPath(); ctx.arc(800, 242, 126, 0, Math.PI * 2); ctx.stroke();
      ctx.strokeStyle = '#6bffcf'; ctx.lineWidth = 5;
      ctx.beginPath(); ctx.arc(800, 242, 102, 0, Math.PI * 2); ctx.stroke();
      // Lightning bolt
      ctx.fillStyle = '#ffe459';
      ctx.beginPath();
      ctx.moveTo(820, 146); ctx.lineTo(754, 248); ctx.lineTo(806, 248);
      ctx.lineTo(780, 338); ctx.lineTo(848, 228); ctx.lineTo(796, 228);
      ctx.closePath(); ctx.fill();

      ctx.fillStyle = '#041f29'; ctx.fillRect(0, 418, 1024, 94);
      ctx.fillStyle = '#ffffff'; ctx.font = '900 92px sans-serif';
      ctx.fillText('VIR AUTO EV', 54, 166);
      ctx.fillStyle = '#92ffd8'; ctx.font = '800 44px sans-serif';
      ctx.fillText('MOBIL LISTRIK MASA DEPAN', 58, 238);
      drawRoundedRect(ctx, 58, 276, 420, 66, 14);
      ctx.fillStyle = '#ffffff'; ctx.fill();
      ctx.fillStyle = '#063d4a'; ctx.font = '900 34px sans-serif';
      ctx.fillText('JARAK TEMPUH 680 KM', 80, 321);
      ctx.fillStyle = '#b4f5e4'; ctx.font = '700 26px sans-serif';
      ctx.fillText('JAKARTA SMART MOBILITY  •  ZERO EMISI', 58, 474);
      list.push(finish(c));
    })();

    // Billboard 4: WARKOP VIR 24 JAM (Authentic Indonesian Modern Cafe)
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#0b3b24');
      bg.addColorStop(0.55, '#135e37');
      bg.addColorStop(1, '#e68a00');
      ctx.fillStyle = bg; ctx.fillRect(0, 0, 1024, 512);

      // Decorative diagonal ribbon
      ctx.fillStyle = 'rgba(255,220,90,0.18)';
      ctx.beginPath(); ctx.moveTo(580, 0); ctx.lineTo(1024, 0); ctx.lineTo(1024, 512); ctx.lineTo(440, 512); ctx.fill();

      // Badge 24 JAM
      ctx.fillStyle = '#ffda38';
      ctx.beginPath(); ctx.arc(820, 256, 134, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#ffffff'; ctx.lineWidth = 10; ctx.stroke();
      ctx.fillStyle = '#123822'; ctx.font = '900 84px sans-serif';
      ctx.fillText('24', 766, 258);
      ctx.font = '900 42px sans-serif';
      ctx.fillText('JAM', 772, 312);

      ctx.fillStyle = '#ffffff'; ctx.font = '900 86px sans-serif';
      ctx.fillText('WARKOP VIR', 54, 152);
      drawRoundedRect(ctx, 54, 186, 510, 68, 16);
      ctx.fillStyle = '#ffda38'; ctx.fill();
      ctx.fillStyle = '#0e331e'; ctx.font = '900 36px sans-serif';
      ctx.fillText('KOPI • GORENGAN • WI-FI', 76, 232);
      ctx.fillStyle = '#eafff0'; ctx.font = '700 34px sans-serif';
      ctx.fillText('NONGKRONG SANTAI SEPANJANG JALAN', 54, 326);
      ctx.fillStyle = '#fff0b3'; ctx.font = '800 28px sans-serif';
      ctx.fillText('EXIT TOL 500M DI DEPAN  →', 54, 396);
      list.push(finish(c));
    })();

    // Billboard 5: METRO CINEMA IMAX 4K
    (function () {
      var c = createCanvas(1024, 512), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 1024, 512);
      bg.addColorStop(0, '#12081c');
      bg.addColorStop(0.55, '#420d26');
      bg.addColorStop(1, '#a61c2e');
      ctx.fillStyle = bg; ctx.fillRect(0, 0, 1024, 512);

      // Golden cinema spotlights
      ctx.fillStyle = 'rgba(255,215,90,0.16)';
      ctx.beginPath(); ctx.moveTo(780, 0); ctx.lineTo(940, 0); ctx.lineTo(680, 512); ctx.lineTo(520, 512); ctx.fill();
      ctx.beginPath(); ctx.moveTo(860, 0); ctx.lineTo(990, 0); ctx.lineTo(1024, 512); ctx.lineTo(800, 512); ctx.fill();

      // Film Clapper / Star emblem
      ctx.strokeStyle = '#ffd55a'; ctx.lineWidth = 10;
      drawRoundedRect(ctx, 680, 118, 250, 276, 22); ctx.stroke();
      ctx.fillStyle = '#ffd55a'; ctx.font = '900 72px sans-serif';
      ctx.fillText('IMAX', 708, 252);
      ctx.fillStyle = '#ffffff'; ctx.font = '800 32px sans-serif';
      ctx.fillText('4K LASER', 725, 314);

      ctx.fillStyle = '#ffd55a'; ctx.font = '800 30px sans-serif';
      ctx.fillText('TAYANG HARI INI DI BIOSKOP', 56, 94);
      ctx.fillStyle = '#ffffff'; ctx.font = '900 84px sans-serif';
      ctx.fillText('MOVIEVIR', 52, 198);
      ctx.fillStyle = '#ff6b81'; ctx.font = '900 54px sans-serif';
      ctx.fillText('JAKARTA DRIFT', 56, 276);
      ctx.fillStyle = '#ffd55a'; ctx.fillRect(56, 308, 530, 5);
      ctx.fillStyle = '#f2e8f5'; ctx.font = '700 28px sans-serif';
      ctx.fillText('DOLBY ATMOS  •  PENGALAMAN ULTRA HD', 56, 366);
      list.push(finish(c));
    })();

    return list;
  }

  // 5. THREE CRISP 1024x256 INDONESIAN TOLL HIGHWAY GANTRY SIGNS
  function createRoadSigns(aniso) {
    var pairs = [
      ['PUSAT KOTA', 'TOL BANDARA'],
      ['SUDIRMAN / MONAS', 'TOL DALAM KOTA'],
      ['TB SIMATUPANG', 'TOL LAYANG MBZ']
    ];
    return pairs.map(function (p) {
      var c = createCanvas(1024, 256), ctx = c.getContext('2d');
      var bg = ctx.createLinearGradient(0, 0, 0, 256);
      bg.addColorStop(0, '#0a7a3e');
      bg.addColorStop(1, '#06572b');
      ctx.fillStyle = bg; ctx.fillRect(0, 0, 1024, 256);

      ctx.strokeStyle = '#f5faf7'; ctx.lineWidth = 10;
      drawRoundedRect(ctx, 12, 12, 1000, 232, 16); ctx.stroke();

      // Center divider
      ctx.fillStyle = '#f5faf7';
      ctx.fillRect(508, 28, 8, 200);

      // Left destination
      ctx.textAlign = 'center';
      ctx.fillStyle = '#ffffff';
      ctx.font = '900 44px sans-serif';
      ctx.fillText(p[0], 260, 96);

      // Right destination (yellow toll highlight)
      ctx.fillStyle = '#ffe359';
      ctx.font = '900 44px sans-serif';
      ctx.fillText(p[1], 764, 96);

      // Crisp downward lane arrows
      function arrow(cx, col) {
        ctx.fillStyle = col;
        ctx.fillRect(cx - 8, 130, 16, 62);
        ctx.beginPath();
        ctx.moveTo(cx - 26, 178); ctx.lineTo(cx + 26, 178); ctx.lineTo(cx, 214);
        ctx.closePath(); ctx.fill();
      }
      arrow(165, '#ffffff'); arrow(355, '#ffffff');
      arrow(670, '#ffe359'); arrow(860, '#ffe359');

      return configureTexture(new THREE.CanvasTexture(c), aniso, 1, 1, true, true);
    });
  }

  // 6. PROCEDURAL PMREM ENVIRONMENT MAP FOR GLOSSY METALLIC & GLASS REFLECTIONS
  function createEnvMap(renderer) {
    var pmrem = new THREE.PMREMGenerator(renderer);
    pmrem.compileEquirectangularShader();
    var envScene = new THREE.Scene();

    var skyGeo = new THREE.SphereGeometry(50, 24, 16);
    var skyCanvas = createCanvas(512, 256), ctx = skyCanvas.getContext('2d');
    var g = ctx.createLinearGradient(0, 0, 0, 256);
    g.addColorStop(0.0, '#143c7a');
    g.addColorStop(0.38, '#5ea1e0');
    g.addColorStop(0.50, '#f2e6dc');
    g.addColorStop(0.55, '#646c78');
    g.addColorStop(1.0, '#1b2029');
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 512, 256);

    // Bright sun specular reflection spot
    var sg = ctx.createRadialGradient(340, 82, 4, 340, 82, 42);
    sg.addColorStop(0, '#ffffff');
    sg.addColorStop(0.4, '#ffebba');
    sg.addColorStop(1, 'rgba(255,235,186,0)');
    ctx.fillStyle = sg;
    ctx.fillRect(280, 30, 120, 110);

    var skyTex = new THREE.CanvasTexture(skyCanvas);
    if ('colorSpace' in skyTex && THREE.SRGBColorSpace) skyTex.colorSpace = THREE.SRGBColorSpace;
    else skyTex.encoding = THREE.sRGBEncoding;

    var dome = new THREE.Mesh(skyGeo, new THREE.MeshBasicMaterial({ map: skyTex, side: THREE.BackSide }));
    envScene.add(dome);

    var rt = pmrem.fromScene(envScene, 0.035);
    skyGeo.dispose();
    skyTex.dispose();
    pmrem.dispose();
    return rt.texture;
  }

  global.VirTextures = {
    createAll: function (renderer) {
      var aniso = Math.min(16, renderer.capabilities.getMaxAnisotropy());
      return {
        asphalt: createAsphaltPBR(aniso),
        concrete: createConcretePBR(aniso),
        buildings: [
          createBuildingStyle(aniso, 0),
          createBuildingStyle(aniso, 1),
          createBuildingStyle(aniso, 2),
          createBuildingStyle(aniso, 3)
        ],
        billboards: createBillboards(aniso),
        roadSigns: createRoadSigns(aniso),
        envMap: createEnvMap(renderer)
      };
    }
  };
})(window);
