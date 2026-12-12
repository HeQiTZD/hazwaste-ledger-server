using namespace System.Security.Cryptography
using namespace System.Security.Cryptography.X509Certificates
$ErrorActionPreference='Stop'
New-Item -ItemType Directory -Force cert | Out-Null
$caKey=[RSA]::Create(3072)
$key=[RSA]::Create(2048)
$start=[DateTimeOffset]::UtcNow.AddMinutes(-10)
$caReq=[CertificateRequest]::new('CN=Hazwaste Task2 Local CA',$caKey,[HashAlgorithmName]::SHA256,[RSASignaturePadding]::Pkcs1)
$caReq.CertificateExtensions.Add([X509BasicConstraintsExtension]::new($true,$true,0,$true))
$caReq.CertificateExtensions.Add([X509KeyUsageExtension]::new([X509KeyUsageFlags]::KeyCertSign,$true))
$caSki=[X509SubjectKeyIdentifierExtension]::new($caReq.PublicKey,$false)
$caReq.CertificateExtensions.Add($caSki)
$ca=$caReq.CreateSelfSigned($start,$start.AddDays(100))
$req=[CertificateRequest]::new('CN=localhost',$key,[HashAlgorithmName]::SHA256,[RSASignaturePadding]::Pkcs1)
$san=[SubjectAlternativeNameBuilder]::new()
$san.AddDnsName('localhost')
$san.AddIpAddress([Net.IPAddress]::Loopback)
$req.CertificateExtensions.Add($san.Build())
$req.CertificateExtensions.Add([X509BasicConstraintsExtension]::new($false,$false,0,$true))
$req.CertificateExtensions.Add([X509SubjectKeyIdentifierExtension]::new($req.PublicKey,$false))
$req.CertificateExtensions.Add([X509AuthorityKeyIdentifierExtension]::CreateFromSubjectKeyIdentifier($caSki))
$req.CertificateExtensions.Add([X509KeyUsageExtension]::new(([X509KeyUsageFlags]::DigitalSignature -bor [X509KeyUsageFlags]::KeyEncipherment),$true))
$oids=[OidCollection]::new()
[void]$oids.Add([Oid]::new('1.3.6.1.5.5.7.3.1'))
$req.CertificateExtensions.Add([X509EnhancedKeyUsageExtension]::new($oids,$false))
$leaf=$req.Create($ca,$start,$start.AddDays(90),[RandomNumberGenerator]::GetBytes(16))
$ca.ExportCertificatePem() | Set-Content cert/ca.crt -Encoding ascii
$key.ExportPkcs8PrivateKeyPem() | Set-Content cert/server.key -Encoding ascii
$leaf.ExportCertificatePem() | Set-Content cert/server.crt -Encoding ascii
$leaf.NotAfter
$leaf.Dispose()
$ca.Dispose()
$key.Dispose()
$caKey.Dispose()
